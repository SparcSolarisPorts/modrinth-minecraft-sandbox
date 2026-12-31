package com.modrinth.sandbox;

import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Objects;
import java.util.OptionalInt;

/** A native environment. Children may outlive the environment. */
public final class Sandbox implements AutoCloseable {
    static {
        System.loadLibrary("modrinth_sandbox_jni");
    }

    public enum Stdio { DISCARD, INHERIT, PIPE }

    /** Mutable configuration; do not modify during spawn. */
    public static final class Command {
        public final String executable;
        public final List<String> args = new ArrayList<>();
        public final List<String> ensureDirsExist = new ArrayList<>();
        public final List<String> readOnlyPaths = new ArrayList<>();
        public final List<String> readWritePaths = new ArrayList<>();
        public final List<String> passthroughEnvironment = new ArrayList<>();
        public final Map<String, String> extraEnvironment = new LinkedHashMap<>();
        public String workingDirectory;
        public boolean allowNetwork, isJvm;
        public boolean dieWithParent = true;
        public Stdio stdin = Stdio.DISCARD, stdout = Stdio.INHERIT, stderr = Stdio.INHERIT;
        public String appContainerName = "ModrinthMinecraftSandbox";
        public String appContainerDescription = "Sandbox for Minecraft instances created by modrinth-sandbox";

        public Command(String executable, String... args) {
            this.executable = Objects.requireNonNull(executable);
            this.args.addAll(List.of(args));
        }
    }

    public record ExitStatus(boolean success, OptionalInt code) {}

    private long handle;

    public Sandbox() throws IOException { this(false); }

    private Sandbox(boolean noop) throws IOException { handle = create(noop); }

    /** Explicitly disables isolation. Never used as a fallback. */
    public static Sandbox unsandboxed() throws IOException { return new Sandbox(true); }

    private static long live(long value) {
        if (value == 0) throw new IllegalStateException("Native resource is closed");
        return value;
    }

    private static byte[] encode(String text) {
        if (text.indexOf('\0') >= 0 || !StandardCharsets.UTF_8.newEncoder().canEncode(text)) {
            throw new IllegalArgumentException("Expected valid Unicode without NUL");
        }
        return text.getBytes(StandardCharsets.UTF_8);
    }

    private static byte[][] encode(List<String> strings) {
        return strings.stream().map(Sandbox::encode).toArray(byte[][]::new);
    }

    public Child spawn(Command c) throws IOException {
        var env = new LinkedHashMap<>(c.extraEnvironment);
        byte[][][] fields = {
            encode(List.of(c.executable, c.appContainerName, c.appContainerDescription)),
            encode(c.args), encode(c.ensureDirsExist), encode(c.readOnlyPaths),
            encode(c.readWritePaths), encode(c.passthroughEnvironment),
            encode(List.copyOf(env.keySet())), encode(List.copyOf(env.values())),
            encode(c.workingDirectory == null ? List.of() : List.of(c.workingDirectory))
        };
        Child child = new Child();
        synchronized (this) {
            child.handle = launch(live(handle), fields, c.allowNetwork, c.isJvm, c.dieWithParent,
                    c.stdin.ordinal(), c.stdout.ordinal(), c.stderr.ordinal());
        }
        return child;
    }

    @Override public synchronized void close() {
        if (handle != 0) freeEnv(handle);
        handle = 0;
    }

    /** Taken pipes are owned separately and must also be closed. */
    public static final class Child implements AutoCloseable {
        private long handle;
        private Child() {}

        public synchronized long pid() throws IOException { return id(live(handle)); }
        public synchronized void kill() throws IOException { terminate(live(handle)); }

        /** Returns null while the process is running. */
        public synchronized ExitStatus tryWait() throws IOException {
            int[] result = new int[3];
            if (!poll(live(handle), result)) return null;
            return new ExitStatus(result[0] != 0,
                    result[1] != 0 ? OptionalInt.of(result[2]) : OptionalInt.empty());
        }

        public ExitStatus waitFor() throws IOException, InterruptedException {
            ExitStatus status;
            while ((status = tryWait()) == null) Thread.sleep(10);
            return status;
        }

        /** Returns null unless stdin is piped and has not already been taken. */
        public synchronized OutputStream takeStdin() throws IOException {
            PipeOutput stream = new PipeOutput();
            stream.handle = takeInput(live(handle));
            return stream.handle == 0 ? null : stream;
        }

        public InputStream takeStdout() throws IOException { return output(false); }
        public InputStream takeStderr() throws IOException { return output(true); }

        private synchronized InputStream output(boolean stderr) throws IOException {
            PipeInput stream = new PipeInput();
            stream.handle = takeOutput(live(handle), stderr);
            return stream.handle == 0 ? null : stream;
        }

        @Override public synchronized void close() {
            if (handle != 0) freeChild(handle);
            handle = 0;
        }
    }

    private static final class PipeInput extends InputStream {
        private long handle;
        @Override public int read() throws IOException {
            byte[] b = new byte[1];
            return read(b, 0, 1) < 0 ? -1 : b[0] & 255;
        }
        @Override public synchronized int read(byte[] b, int off, int len) throws IOException {
            Objects.checkFromIndexSize(off, len, b.length);
            if (handle == 0) throw new IOException("Pipe closed");
            return len == 0 ? 0 : readPipe(handle, b, off, len);
        }
        @Override public synchronized void close() {
            if (handle != 0) freeReader(handle);
            handle = 0;
        }
    }

    private static final class PipeOutput extends OutputStream {
        private long handle;
        @Override public void write(int b) throws IOException { write(new byte[]{(byte)b}); }
        @Override public synchronized void write(byte[] b, int off, int len) throws IOException {
            Objects.checkFromIndexSize(off, len, b.length);
            if (handle == 0) throw new IOException("Pipe closed");
            while (len > 0) {
                int n = writePipe(handle, b, off, len);
                if (n == 0) throw new IOException("Pipe write made no progress");
                off += n;
                len -= n;
            }
        }
        @Override public synchronized void flush() throws IOException {
            if (handle == 0) throw new IOException("Pipe closed");
            flushPipe(handle);
        }
        @Override public synchronized void close() {
            if (handle != 0) freeWriter(handle);
            handle = 0;
        }
    }

    private static void fail(byte[] message) throws IOException {
        throw new IOException(new String(message, StandardCharsets.UTF_8));
    }

    private static native long create(boolean noop) throws IOException;
    private static native long launch(long env, byte[][][] fields, boolean network, boolean jvm,
            boolean dieWithParent, int stdin, int stdout, int stderr) throws IOException;
    private static native void freeEnv(long env);
    private static native long id(long child) throws IOException;
    private static native boolean poll(long child, int[] result) throws IOException;
    private static native void terminate(long child) throws IOException;
    private static native void freeChild(long child);
    private static native long takeInput(long child) throws IOException;
    private static native long takeOutput(long child, boolean stderr) throws IOException;
    private static native int readPipe(long reader, byte[] b, int off, int len) throws IOException;
    private static native int writePipe(long writer, byte[] b, int off, int len) throws IOException;
    private static native void flushPipe(long writer) throws IOException;
    private static native void freeReader(long reader);
    private static native void freeWriter(long writer);
}
