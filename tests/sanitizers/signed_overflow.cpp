// Deliberately wrong: overflows a signed int, for UndefinedBehaviorSanitizer to report.
#include <climits>

int main() {
    volatile int largest = INT_MAX;
    volatile int result = largest + 1;
    return result == 0 ? 1 : 0;
}
