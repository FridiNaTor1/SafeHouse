package org.safehouse.android;

/** Budget for concurrent conversion work, separate from the world's own loading tables. */
final class ConversionBudget {
    final int threads;
    final int mib;

    private ConversionBudget(int threads, int mib) {
        this.threads = threads;
        this.mib = mib;
    }

    static ConversionBudget choose(long totalBytes, long availableBytes, long thresholdBytes,
                                   boolean lowMemory, int cores) {
        if (lowMemory || totalBytes <= 0 || thresholdBytes < 0 || availableBytes <= thresholdBytes)
            return new ConversionBudget(1, 64);
        // Keep Android's low-memory reserve untouched. Use at most 1/8 of remaining
        // headroom and 1/40 of physical memory for admission of parallel jobs.
        long headroom = (Math.min(totalBytes, availableBytes) - thresholdBytes) >> 20;
        long totalMiB = totalBytes >> 20;
        long budget = Math.min(headroom / 8, totalMiB / 40);
        int workers = cores >= 4 && totalMiB >= 5120 && headroom >= 1536 ? 2 : 1;
        return new ConversionBudget(workers, (int) Math.max(64, Math.min(256, budget)));
    }
}
