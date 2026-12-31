import com.modrinth.sandbox.Sandbox;
import java.io.IOException;
import java.nio.charset.StandardCharsets;

class Smoke {
    public static void main(String[] args) throws Exception {
        var command = new Sandbox.Command("/bin/sh", "-c",
                "read -r line; printf '%s' \"$line:$1:$VALUE\"; printf err >&2; exit 7",
                "smoke", "\ud83c\udf0d");
        command.extraEnvironment.put("VALUE", "caf\u00e9");
        command.stdin = command.stdout = command.stderr = Sandbox.Stdio.PIPE;
        try (var sandbox = Sandbox.unsandboxed()) {
            try (var child = sandbox.spawn(command);
                 var out = child.takeStdout(); var err = child.takeStderr()) {
                if (child.pid() == 0 || child.takeStdout() != null) throw new AssertionError();
                try (var in = child.takeStdin()) {
                    in.write("hello\n".getBytes(StandardCharsets.UTF_8));
                }
                if (!new String(out.readAllBytes(), StandardCharsets.UTF_8).equals("hello:\ud83c\udf0d:caf\u00e9"))
                    throw new AssertionError("stdout mismatch");
                if (!new String(err.readAllBytes(), StandardCharsets.UTF_8).equals("err"))
                    throw new AssertionError("stderr mismatch");
                var status = child.waitFor();
                if (status.success() || status.code().orElseThrow() != 7) throw new AssertionError(status);
            }
            try (var unexpected = sandbox.spawn(new Sandbox.Command("/dev/null/missing"))) {
                throw new AssertionError("Unexpected spawn: " + unexpected.pid());
            } catch (IOException expected) {
                if (expected.getMessage().isEmpty()) throw new AssertionError(expected);
            }
        }
    }
}
