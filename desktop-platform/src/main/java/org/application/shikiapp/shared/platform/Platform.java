package org.application.shikiapp.shared.platform;

import java.util.Locale;
import java.util.Objects;

public final class Platform {
    private static final String OS_NAME = System.getProperty("os.name", "").toLowerCase(Locale.ROOT);
    private static final String OS_ARCH = System.getProperty("os.arch", "").toLowerCase(Locale.ROOT);
    private static final boolean WINDOWS = OS_NAME.startsWith("windows");
    private static final boolean LINUX = OS_NAME.startsWith("linux");
    private static final String USER_HOME = System.getProperty("user.home");
    private static final String PACKAGED_APP_PATH = System.getProperty("jpackage.app-path");
    private static final String APPLICATION_RESOURCES_DIR = System.getProperty("compose.application.resources.dir");

    private Platform() {
    }

    public static String getOsName() {
        return OS_NAME;
    }

    public static String getOsArch() {
        return OS_ARCH;
    }

    public static boolean isWindows() {
        return WINDOWS;
    }

    public static boolean isLinux() {
        return LINUX;
    }

    public static String getUserHome() {
        return Objects.requireNonNull(USER_HOME);
    }

    public static String getPackagedAppPath() {
        return PACKAGED_APP_PATH;
    }

    public static String getApplicationResourcesDir() {
        return APPLICATION_RESOURCES_DIR;
    }

    public static String getAppData() {
        return System.getenv("APPDATA");
    }

    public static String getXdgDataHome() {
        return System.getenv("XDG_DATA_HOME");
    }

    public static String getSystemRoot() {
        return System.getenv("SystemRoot");
    }
}
