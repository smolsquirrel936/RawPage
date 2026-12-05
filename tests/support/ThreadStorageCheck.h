// tests/support/ThreadStorageCheck -- sees a `thread_local` destroyed after its thread's storage was freed. Stage 8 guide
// I-15 and I-11's crash; convention 26 (Implementation-Plan.md §1.5). Windows only.
//
// WHY IT EXISTS. Nothing showed either fault. What was freed has usually not been written over yet, so the destructor reads
// what it expects; and when it does not, Windows runs it inside an exception guard of its own and the access violation ends
// there. The release suite passed over one and the debug suite died of it once.
//
// WHAT IT DOES, from before the first case, in every suite that compiles it in: it writes 0xDD over whatever
// libgcc_s_seh-1.dll frees, and keeps it -- every `thread_local` of this process and of Qt is in storage that DLL gives --
// and it counts the access violations of a thread that has given its storage back. A process that counted one it was not
// told to expect ends with exit code 1, after Catch2's own summary, naming the case running at the time.
//
// WHAT IT DOES NOT SEE (convention 19): a destructor that reads a freed NUMBER, which is wrong and faults nowhere; and a
// thread still ending when the process does.

#ifndef RAWPAGE_TESTS_SUPPORT_THREADSTORAGECHECK_H
#define RAWPAGE_TESTS_SUPPORT_THREADSTORAGECHECK_H

namespace rawpage::tests {

// How many blocks were written over as they were freed. Zero after a thread that used one means the check is not working.
long threadStorageFreed();

// How many destructors read one afterwards.
long threadStorageFaults();

// `count` of them were a case's own control, and do not fail the process.
void expectThreadStorageFaults(long count);

} // namespace rawpage::tests

#endif // RAWPAGE_TESTS_SUPPORT_THREADSTORAGECHECK_H
