// VIOLATION: a std::thread held as a member.
#include <thread>
class Runner {
    std::thread worker_;
};
