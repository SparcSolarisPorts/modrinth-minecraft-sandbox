# modrinth-sandbox Java bindings (JNI)

The Java API uses JNI to call the C interface of [modrinth-sandbox](../README.md). Use JDK 17 or later. Put the directory containing `modrinth_sandbox_jni` on `java.library.path` and make the Rust shared library available to the platform loader.

## Build

Build from the repository root with Cargo, CMake 3.20+, a C11 compiler and `JAVA_HOME` pointing to your JDK:

```sh
cargo build --release -p modrinth-sandbox
cmake -S packages/modrinth-sandbox/jni -B target/sandbox-jni
cmake --build target/sandbox-jni --config Release
```

## Smoke test

On Unix, run the smoke test from the repository root:

```sh
ctest --test-dir target/sandbox-jni -C Release --output-on-failure
```

The test runs a trusted, **unsandboxed** shell command. It checks the JNI bridge, not process isolation.

## Launch a sandboxed process

Save the example as `Launch.java`. On Solaris or Linux with a single-configuration CMake generator, run it from the repository root:

```sh
LD_LIBRARY_PATH="$PWD/target/release${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
  java -Djava.library.path=target/sandbox-jni -cp target/sandbox-jni/modrinth-sandbox.jar Launch.java
```

```java
import com.modrinth.sandbox.Sandbox;

class Launch {
    public static void main(String[] args) throws Exception {
        var command = new Sandbox.Command("/usr/bin/echo", "Hello from the sandbox");
        try (var sandbox = new Sandbox(); var child = sandbox.spawn(command)) {
            System.out.println(child.waitFor());
        }
    }
}
```

## Isolation and resource management

`new Sandbox()` requests isolation. `Sandbox.unsandboxed()` explicitly disables it and should only be used for trusted commands. Native failures throw `IOException`. For piped I/O, take each stream once and close it separately. Drain stdout and stderr concurrently before waiting to avoid blocking the child on a full pipe. Closing a child handle is not a substitute for waiting for the process.
