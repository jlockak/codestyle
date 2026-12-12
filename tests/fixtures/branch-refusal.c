int f(int x) {
#if FEATURE
    if (x) {
#else
    if (x)
#endif
        return 1;
#if FEATURE
    }
#endif
    return 0;
}
