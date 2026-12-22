// Deliberately wrong: reads one element past a heap array, for AddressSanitizer to report.
int main() {
    volatile int index = 4;
    int* values = new int[4]{};
    const int result = values[index];
    delete[] values;
    return result;
}
