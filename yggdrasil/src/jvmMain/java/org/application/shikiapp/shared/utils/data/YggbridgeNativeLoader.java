package org.application.shikiapp.shared.utils.data;

import org.application.shikiapp.shared.network.YggbridgeNative;
import org.application.shikiapp.shared.platform.Platform;

import java.nio.file.Files;
import java.nio.file.Path;

public final class YggbridgeNativeLoader {
    private YggbridgeNativeLoader() {
    }

    public static YggbridgeNative load() {
        String architecture = Platform.getOsArch();
        if (!architecture.equals("amd64") && !architecture.equals("x86_64")) {
            throw new IllegalStateException("Unsupported Yggdrasil architecture: " + architecture);
        }

        Path library;
        if (Platform.isWindows()) {
            library = Path.of("yggbridge", "windows-x64", "yggbridge.dll");
        } else if (Platform.isLinux()) {
            library = Path.of("yggbridge", "linux-x64", "libyggbridge.so");
        } else {
            throw new IllegalStateException("Unsupported Yggdrasil platform: " + Platform.getOsName());
        }

        String resources = Platform.getApplicationResourcesDir();
        if (resources != null && !resources.isBlank()) {
            Path packaged = Path.of(resources).resolve(library);
            if (Files.isRegularFile(packaged)) {
                return new YggbridgeNative(packaged.toAbsolutePath());
            }
        }

        Path path = Path.of("files").resolve(library);
        if (Files.isRegularFile(path)) {
            return new YggbridgeNative(path.toAbsolutePath());
        }

        path = Path.of("desktopApp", "files").resolve(library);
        if (Files.isRegularFile(path)) {
            return new YggbridgeNative(path.toAbsolutePath());
        }

        throw new IllegalStateException("Yggdrasil library not found: " + library);
    }
}
