package org.application.shikiapp.shared.platform;

import static java.lang.foreign.ValueLayout.ADDRESS;
import static java.lang.foreign.ValueLayout.JAVA_INT;

import java.awt.Rectangle;
import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.Linker;
import java.lang.foreign.MemoryLayout;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.SymbolLookup;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;

public final class WindowsFullscreen {
    private static final int GWL_STYLE = -16;
    private static final int WS_CAPTION = 0x00C00000;
    private static final int WS_THICKFRAME = 0x00040000;
    private static final int MONITOR_DEFAULTTONEAREST = 2;
    private static final int SWP_NOZORDER = 0x0004;
    private static final int SWP_NOACTIVATE = 0x0010;
    private static final int SWP_FRAMECHANGED = 0x0020;

    private static final SymbolLookup USER32 = SymbolLookup.libraryLookup("user32.dll", Arena.global());
    private static final MethodHandle GET_STYLE = function("GetWindowLongW", JAVA_INT, ADDRESS, JAVA_INT);
    private static final MethodHandle SET_STYLE = function("SetWindowLongW", JAVA_INT, ADDRESS, JAVA_INT, JAVA_INT);
    private static final MethodHandle GET_RECT = function("GetWindowRect", JAVA_INT, ADDRESS, ADDRESS);
    private static final MethodHandle MONITOR = function("MonitorFromWindow", ADDRESS, ADDRESS, JAVA_INT);
    private static final MethodHandle MONITOR_INFO = function("GetMonitorInfoW", JAVA_INT, ADDRESS, ADDRESS);
    private static final MethodHandle SET_POS = function("SetWindowPos", JAVA_INT, ADDRESS, ADDRESS, JAVA_INT, JAVA_INT, JAVA_INT, JAVA_INT, JAVA_INT);

    private final MemorySegment window;
    private final int style;
    private final Rectangle bounds;

    private WindowsFullscreen(MemorySegment window, int style, Rectangle bounds) {
        this.window = window;
        this.style = style;
        this.bounds = bounds;
    }

    private static MethodHandle function(String name, ValueLayout result, MemoryLayout... args) {
        return Linker.nativeLinker().downcallHandle(USER32.findOrThrow(name), FunctionDescriptor.of(result, args));
    }

    private static Rectangle rectangle(MemorySegment data) {
        int left = data.get(JAVA_INT, 0);
        int top = data.get(JAVA_INT, 4);
        return new Rectangle(left, top, data.get(JAVA_INT, 8) - left, data.get(JAVA_INT, 12) - top);
    }

    public static WindowsFullscreen enter(long handle) throws Throwable {
        if (handle == 0) return null;
        MemorySegment window = MemorySegment.ofAddress(handle);
        try (Arena arena = Arena.ofConfined()) {
            int style = (int) GET_STYLE.invokeExact(window, GWL_STYLE);
            MemorySegment rect = arena.allocate(16, 4);
            if (style == 0 || (int) GET_RECT.invokeExact(window, rect) == 0) return null;

            MemorySegment monitor = (MemorySegment) MONITOR.invokeExact(window, MONITOR_DEFAULTTONEAREST);
            MemorySegment info = arena.allocate(40, 4);
            info.set(JAVA_INT, 0, (int) info.byteSize());
            if ((int) MONITOR_INFO.invokeExact(monitor, info) == 0) return null;

            WindowsFullscreen previous = new WindowsFullscreen(window, style, rectangle(rect));
            if (previous.apply(style & ~(WS_CAPTION | WS_THICKFRAME), rectangle(info.asSlice(4)))) {
                return previous;
            }
            previous.restore();
            return null;
        }
    }

    public boolean restore() throws Throwable {
        return apply(style, bounds);
    }

    private boolean apply(int style, Rectangle bounds) throws Throwable {
        if ((int) SET_STYLE.invokeExact(window, GWL_STYLE, style) == 0) return false;
        int flags = SWP_FRAMECHANGED | SWP_NOACTIVATE | SWP_NOZORDER;
        return (int) SET_POS.invokeExact(window, MemorySegment.NULL, bounds.x, bounds.y, bounds.width, bounds.height, flags) != 0;
    }
}
