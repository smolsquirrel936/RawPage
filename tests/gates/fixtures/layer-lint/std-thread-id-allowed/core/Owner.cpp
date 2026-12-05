// ALLOWED: none of these starts a thread. A comment may say std::thread worker; as well.
#include <thread>
std::thread::id owner;
void own() { owner = std::this_thread::get_id(); }
unsigned workers() { return std::thread::hardware_concurrency() / 2; }
