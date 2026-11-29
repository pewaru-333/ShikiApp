package org.application.shikiapp.shared.platform;

import static java.nio.charset.StandardCharsets.UTF_16LE;
import static java.nio.charset.StandardCharsets.UTF_8;

import java.io.InputStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Base64;
import java.util.concurrent.TimeUnit;

public final class Windows {
    private static final String BUNDLE = "Microsoft.AV1VideoExtension_2.0.35.0.AppxBundle";

    private Windows() {
    }

    public static void installCodecAV1() {
        if (Platform.isWindows()) {
            Thread.startVirtualThread(Windows::installAv1);
        }
    }

    private static void installAv1() {
        try {
            String resources = Platform.getApplicationResourcesDir();
            if (resources == null) {
                return;
            }

            Path bundle = Path.of(resources, "codecs", BUNDLE).toAbsolutePath();
            if (!Files.isRegularFile(bundle)) {
                return;
            }

            String systemRoot = Platform.getSystemRoot();
            if (systemRoot == null) {
                return;
            }

            Path powershell = Path.of(systemRoot, "System32", "WindowsPowerShell", "v1.0", "powershell.exe");
            String script;
            try (InputStream input = Windows.class.getResourceAsStream("/codec-av1-windows.ps1")) {
                if (input == null) return;
                script = new String(input.readAllBytes(), UTF_8);
            }

            String encodedScript = Base64.getEncoder().encodeToString(script.getBytes(UTF_16LE));
            ProcessBuilder builder = new ProcessBuilder(
                    powershell.toString(),
                    "-NoProfile",
                    "-NonInteractive",
                    "-WindowStyle", "Hidden",
                    "-EncodedCommand", encodedScript
            )
                    .redirectErrorStream(true)
                    .redirectOutput(ProcessBuilder.Redirect.DISCARD);
            builder.environment().put("SHIKI_PLAYER_AV1_PACKAGE", bundle.toString());

            Process process = builder.start();
            try {
                process.waitFor(20, TimeUnit.SECONDS);
            } finally {
                if (process.isAlive()) {
                    process.destroyForcibly();
                }
            }
        } catch (InterruptedException _) {
            Thread.currentThread().interrupt();
        } catch (Exception _) {
        }
    }
}
