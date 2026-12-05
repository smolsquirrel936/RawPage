// VIOLATION: a vector of them, the way a pool holds its workers.
#include <thread>
#include <vector>
class Pool {
    std::vector<std::thread> workers_;
};
