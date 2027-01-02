int main() {
    int arr[5];
    int i = 0;
    while (i < 5) {
        arr[i] = i + 1;
        i += 1;
    }

    int sum = 0;
    i = 0;
    while (i < 5) {
        sum += arr[i];
        i += 1;
    }
    println(sum);
    return 0;
}
