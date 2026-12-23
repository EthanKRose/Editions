// Deliberately wrong: two threads change an int without a lock, for ThreadSanitizer to report.
#include <thread>

int main() {
    int value = 0;
    std::thread other([&value] { ++value; });
    ++value;
    other.join();
    return value == 2 ? 0 : 1;
}
