int main() {
    int i = 0;
    int sum = 0;
    while (i < 300) {
        int item[1];
        item[0] = i;
        sum += item[0];
        i += 1;
    }
    println(sum);
    return 0;
}
