package org.epocanva.ime;

/** Internal JNI ABI. A failed call never authorizes use of output arrays. */
final class NativeBridge {
    static { System.loadLibrary("epocanva_ime"); }
    static final int OK = 0, INVALID = 1, RESOURCE = 2, CLOSED = 3, WRONG_THREAD = 4,
            STALE = 5, BUSY = 6, DENIED = 7, INTERNAL = 8;
    static final int ROWS = 8;

    private NativeBridge() {}
    static native int create(byte[] model, byte[] expansions, long[] runtime);
    static native int release(long runtime);
    static native int open(long runtime, boolean normal, long[] sessionAndGeneration);
    static native int close(long session);
    // ids = generation, version, row count, candidate IDs. texts = preedit, rows.
    static native int input(long session, long generation, String preedit, long[] ids, String[] texts);
    static native int select(long session, long generation, long version, long candidate,
                             long[] commitToken, String[] commitText);
    static native int ack(long session, long generation, long commitToken, boolean accepted);
    // Whole IME-owned buffer only. Returns UTF-16 code units to retain or -1.
    static native int previous(String preedit);
}
