// VIOLATION: a std::thread constructed, with no declaration of one on the line.
#include <thread>
void start() { auto worker = std::thread([] {}); worker.join(); }
