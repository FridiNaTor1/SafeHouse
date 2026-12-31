package org.safehouse.android;

public final class ConversionBudgetTest {
    private static void check(long ram, long free, long reserve, boolean pressure, int cores,
                              int expectedThreads, int expectedMiB) {
        ConversionBudget result = ConversionBudget.choose(ram << 20, free << 20, reserve << 20, pressure, cores);
        if (result.threads != expectedThreads || result.mib != expectedMiB)
            throw new AssertionError(ram + " MiB: " + result.threads + " / " + result.mib);
    }

    public static void main(String[] args) {
        check(0, 0, 0, false, 8, 1, 64);
        check(3072, 1600, 256, true, 8, 1, 64);
        check(3840, 2048, 384, false, 8, 1, 96);
        check(7428, 2280, 512, false, 8, 2, 185);
        check(7428, 1280, 512, false, 8, 1, 96);
        check(7428, 512, 512, false, 8, 1, 64);
        check(8192, 1024, 1200, false, 8, 1, 64);
        check(8192, 4096, 480, false, 2, 1, 204);
        check(16384, 8192, 768, false, 12, 2, 256);
    }
}
