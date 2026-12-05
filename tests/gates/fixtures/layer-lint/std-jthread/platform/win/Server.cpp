// VIOLATION: the same thread by its C++20 name.
#include <thread>
void serve() { std::jthread server([] {}); }
