int main() {
    int sum = 0;
    for (int i = 0; i < 6; i += 1) {
        if (i == 2) {
            continue;
        }
        if (i == 5) {
            break;
        }
        sum += i;
    }
    println(sum);

    int n = 0;
    for (; n < 2; n += 1) {
        println(n);
    }

    for (;;) {
        break;
    }
    return 0;
}
