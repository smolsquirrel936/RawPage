// VIOLATION: a std::thread nobody names.
#include <future>
void later() { auto answer = std::async([] { return 1; }); answer.get(); }
