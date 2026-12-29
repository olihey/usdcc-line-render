// Temporary: crashes while another thread waits.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>
static void waitsBeside() { std::this_thread::sleep_for(std::chrono::seconds(60)); }
static void crashesHere(int* nowhere) { *nowhere = 7; }
int main(int argc, char**)
{
    std::thread beside(waitsBeside);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    int* volatile nowhere = argc > 5 ? static_cast<int*>(std::malloc(4)) : nullptr;
    crashesHere(nowhere);
    beside.join();
}
