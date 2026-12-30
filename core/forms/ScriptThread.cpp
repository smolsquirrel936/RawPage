// core/forms/ScriptThread.cpp -- see the header for why there is one thread. Notes here are about HOW.
//
// THE QUEUE is a deque of tasks under one mutex; the worker sleeps on a condition variable. `drain` posts a marker and
// waits for it, so everything posted before it has run.
//
// A DOCUMENT'S STATE is shared between the handle and the tasks it posted: a task that runs after the handle went sees
// `alive` false and does nothing, so its `done` -- which may name a window that no longer exists -- is never called. The
// runtime is made by the first task (so it is BOUND to the script thread from its first instruction) and destroyed by
// the task the handle's destructor posts.
//
// AN ALERT waits on the state's condition variable for `answer`, or for `alive` to fall; the UI's `answer` may come from
// any thread, or never (the window closed with the dialog open -- the destructor wakes the wait, answered Cancel).

#include "core/forms/ScriptThread.h"

#include "core/Log.h"
#include "core/WorkerThread.h"

#include <QThread>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <optional>
#include <utility>

namespace rawpage::core::forms {

struct ScriptThread::Impl {
    std::mutex lock;
    std::condition_variable changed;
    std::deque<std::function<void()>> tasks;
    bool ending = false;
    std::atomic<QThread*> thread{nullptr};
    WorkerThread worker;

    void loop()
    {
        thread.store(QThread::currentThread());
        for (;;) {
            std::function<void()> task;
            {
                std::unique_lock<std::mutex> hold(lock);
                changed.wait(hold, [this] { return ending || !tasks.empty(); });
                if (tasks.empty()) return;   // ending, and nothing left
                task = std::move(tasks.front());
                tasks.pop_front();
            }
            task();
        }
    }
};

ScriptThread::ScriptThread() : d(std::make_unique<Impl>())
{
    d->worker = WorkerThread([impl = d.get()] { impl->loop(); });
}

ScriptThread::~ScriptThread()
{
    {
        const std::lock_guard<std::mutex> hold(d->lock);
        d->ending = true;
    }
    d->changed.notify_all();
    d->worker.join();
}

void ScriptThread::post(std::function<void()> task)
{
    {
        const std::lock_guard<std::mutex> hold(d->lock);
        d->tasks.push_back(std::move(task));
    }
    d->changed.notify_all();
}

bool ScriptThread::isCurrent() const { return QThread::currentThread() == d->thread.load(); }

void ScriptThread::drain()
{
    if (isCurrent()) return;
    std::mutex doneLock;
    std::condition_variable doneChanged;
    bool done = false;
    post([&] {
        const std::lock_guard<std::mutex> hold(doneLock);
        done = true;
        doneChanged.notify_all();
    });
    std::unique_lock<std::mutex> hold(doneLock);
    doneChanged.wait(hold, [&] { return done; });
}

// ---- A document's handle -----------------------------------------------------------------------------------------------

struct DocumentScripts::State {
    QString document;
    ScriptBudget budget;
    std::atomic<bool> alive{true};
    std::atomic<bool> enabled{true};
    std::atomic<bool> stopped{false};
    std::unique_ptr<FieldScript> script;   // made, used and destroyed on the script thread only

    std::mutex lock;   // the presenter, and an alert's answer
    std::condition_variable answered;
    AlertPresenter presenter;
    std::uint64_t asking = 0;              // which alert is being waited for
    std::optional<int> answer;

    FieldScript& runtime(const std::shared_ptr<State>& self)
    {
        if (!script) {
            script = std::make_unique<FieldScript>(budget);
            script->bindToCurrentThread();
            std::weak_ptr<State> weak = self;
            script->setAlertHandler([weak](const ScriptAlert& alert) { return ask(weak, alert); });
        }
        return *script;
    }

    // On the script thread, while a script waits: shows `alert` through the UI and waits for its answer.
    static int ask(const std::weak_ptr<State>& weak, const ScriptAlert& alert)
    {
        const std::shared_ptr<State> self = weak.lock();
        if (!self) return 2;
        AlertPresenter presenter;
        std::uint64_t ticket = 0;
        {
            const std::lock_guard<std::mutex> hold(self->lock);
            presenter = self->presenter;
            ticket = ++self->asking;
            self->answer.reset();
        }
        if (!presenter) {
            RAWPAGE_LOG_INFO(LogSubsystem::Script) << "alert in" << self->document << "answered OK with no one to ask:" << alert.message;
            return 1;
        }
        presenter(alert, [weak, ticket](int button) {
            if (const std::shared_ptr<State> s = weak.lock()) {
                const std::lock_guard<std::mutex> hold(s->lock);
                if (s->asking == ticket && !s->answer) s->answer = button;
                s->answered.notify_all();
            }
        });
        std::unique_lock<std::mutex> hold(self->lock);
        self->answered.wait(hold, [&] { return self->answer.has_value() || !self->alive.load(); });
        return self->answer.value_or(2);   // the window went with the question open: Cancel
    }
};

DocumentScripts::DocumentScripts(ScriptThread& thread, QString document, ScriptBudget budget)
    : state_(std::make_shared<State>()), thread_(thread)
{
    state_->document = std::move(document);
    state_->budget = budget;
}

DocumentScripts::~DocumentScripts()
{
    {
        const std::lock_guard<std::mutex> hold(state_->lock);
        state_->alive.store(false);
        state_->presenter = nullptr;
    }
    state_->answered.notify_all();
    // The runtime is the script thread's to destroy -- after any event already running has ended.
    thread_.post([state = state_] { state->script.reset(); });
}

void DocumentScripts::dispatch(std::shared_ptr<const ScriptForm> form, ScriptEvent event, QString source, QString name, Done done)
{
    thread_.post([state = state_, form = std::move(form), event = std::move(event), source = std::move(source),
                  name = std::move(name), done = std::move(done)] {
        if (!state->alive.load()) return;
        ScriptAnswer answer;
        if (!state->enabled.load()) {
            // D9-15: with scripts off, a declaration is still honoured; anything else is not run, and said.
            answer = nativeRunner()(*form, event, source, name, std::chrono::steady_clock::time_point::max());
        } else {
            FieldScript& script = state->runtime(state);
            answer = script.dispatch(*form, event, source, name);
            state->stopped.store(script.stopped());
        }
        if (done && state->alive.load()) done(answer);
    });
}

void DocumentScripts::commit(std::shared_ptr<const ScriptForm> form, CommitRequest request, Committed done)
{
    thread_.post([state = state_, form = std::move(form), request = std::move(request), done = std::move(done)] {
        if (!state->alive.load()) return;
        ScriptRunner runner;
        if (!state->enabled.load()) {
            runner = nativeRunner();
        } else {
            FieldScript& script = state->runtime(state);
            runner = [&script](const ScriptForm& f, const ScriptEvent& e, const QString& source, const QString& name,
                               std::chrono::steady_clock::time_point deadline) {
                return script.dispatch(f, e, source, name, deadline);
            };
        }
        const CommitAnswer answer = runCommit(*form, request, runner, state->budget.cascade, state->document);
        if (state->script) state->stopped.store(state->script->stopped());
        if (done && state->alive.load()) done(answer);
    });
}

void DocumentScripts::setAlertPresenter(AlertPresenter presenter)
{
    const std::lock_guard<std::mutex> hold(state_->lock);
    state_->presenter = std::move(presenter);
}

void DocumentScripts::setEnabled(bool enabled) { state_->enabled.store(enabled); }

bool DocumentScripts::enabled() const { return state_->enabled.load(); }

bool DocumentScripts::stopped() const { return state_->stopped.load(); }

void DocumentScripts::runAgain(std::function<void()> done)
{
    thread_.post([state = state_, done = std::move(done)] {
        if (!state->alive.load()) return;
        if (state->script) state->script->runAgain();
        state->stopped.store(false);
        if (done) done();
    });
}

const QString& DocumentScripts::document() const { return state_->document; }

} // namespace rawpage::core::forms
