package org.application.shikiapp.shared.utils.player;

import static java.lang.foreign.ValueLayout.ADDRESS;
import static java.lang.foreign.ValueLayout.JAVA_DOUBLE;
import static java.lang.foreign.ValueLayout.JAVA_INT;
import static java.lang.foreign.ValueLayout.JAVA_LONG;

import org.application.shikiapp.shared.platform.Platform;

import java.io.File;
import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.Linker;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.SymbolLookup;
import java.lang.invoke.MethodHandle;
import java.lang.invoke.MethodHandles;

final class Api implements AutoCloseable {
    private static SymbolLookup library;

    private final Arena callbackArena;
    private final NativeCallback callback;
    private final MethodHandle destroy, load, control, resize, selectSubtitle;
    private final Linker linker = Linker.nativeLinker();
    private MemorySegment segment;

    Api(NativeCallback nativeCallback) {
        callback = nativeCallback;
        callbackArena = Arena.ofShared();

        try {
            MethodHandle create = function("create", FunctionDescriptor.of(ADDRESS));
            MethodHandle setCallbacks = function("set_player_callbacks", FunctionDescriptor.ofVoid(ADDRESS, ADDRESS, ADDRESS, ADDRESS, ADDRESS));

            MethodHandle optionsSize = function("load_options_size", FunctionDescriptor.of(JAVA_INT));
            if ((int) optionsSize.invokeExact() != LoadOptions.LAYOUT.byteSize()) {
                throw new IllegalStateException("Invalid LoadOptions size");
            }

            MethodHandle statusSize = function("player_status_size", FunctionDescriptor.of(JAVA_INT));
            if ((int) statusSize.invokeExact() != PlayerStatus.LAYOUT.byteSize()) {
                throw new IllegalStateException("Invalid PlayerStatus size");
            }

            load = function("load_source", FunctionDescriptor.of(JAVA_INT, ADDRESS, ADDRESS));
            destroy = function("destroy", FunctionDescriptor.ofVoid(ADDRESS));
            control = function("control", FunctionDescriptor.of(JAVA_INT, ADDRESS, JAVA_INT, JAVA_DOUBLE));
            resize = function("resize", FunctionDescriptor.of(JAVA_INT, ADDRESS, JAVA_INT, JAVA_INT, JAVA_INT));
            selectSubtitle = function("subtitle_select", FunctionDescriptor.of(JAVA_INT, ADDRESS, JAVA_INT, JAVA_INT));

            MemorySegment state = upcall("onState", FunctionDescriptor.ofVoid(JAVA_LONG, ADDRESS));
            MemorySegment frame = upcall("onFrame", FunctionDescriptor.ofVoid(JAVA_LONG, ADDRESS, JAVA_INT, JAVA_INT, JAVA_INT));
            MemorySegment subtitle = upcall("onSubtitle", FunctionDescriptor.ofVoid(JAVA_LONG, JAVA_INT, JAVA_INT, JAVA_INT));
            MemorySegment error = upcall("onFailure", FunctionDescriptor.ofVoid(JAVA_LONG, JAVA_INT, JAVA_INT, JAVA_INT));

            MemorySegment created = (MemorySegment) create.invokeExact();
            if (created.address() == 0) throw new IllegalStateException();

            segment = created;
            setCallbacks.invokeExact(segment, state, frame, subtitle, error);
        } catch (Throwable failure) {
            try {
                close();
            } catch (RuntimeException | Error error) {
                failure.addSuppressed(error);
            }
            throw invocationFailure(failure);
        }
    }

    private static synchronized SymbolLookup getLibrary() {
        if (library == null) library = SymbolLookup.libraryLookup(getLibraryPath(), Arena.global());
        return library;
    }

    private static String getLibraryPath() {
        String library;
        if (Platform.isWindows()) {
            library = "player/windows/player.dll";
        } else if (Platform.isLinux()) {
            library = "player/linux/libplayer.so";
        } else {
            throw new UnsupportedOperationException();
        }

        String resources = Platform.getApplicationResourcesDir();
        if (resources != null) {
            File file = new File(resources, library);
            if (file.isFile()) {
                return file.getAbsolutePath();
            }
        }

        File file = new File("desktopApp/files", library);
        if (file.isFile()) {
            return file.getAbsolutePath();
        }

        return new File("files", library).getAbsolutePath();
    }

    private MethodHandle function(String name, FunctionDescriptor descriptor) {
        return linker.downcallHandle(getLibrary().findOrThrow(name), descriptor);
    }

    private MemorySegment upcall(String name, FunctionDescriptor descriptor) throws ReflectiveOperationException {
        return linker.upcallStub(
                MethodHandles.lookup()
                        .findVirtual(Api.class, name, descriptor.toMethodType())
                        .bindTo(this),
                descriptor,
                callbackArena
        );
    }

    @SuppressWarnings("unused")
    private void onState(long request, MemorySegment status) {
        try {
            callback.onState(request, PlayerStatus.read(status));
        } catch (Throwable _) {
            onFailure(request);
        }
    }

    @SuppressWarnings("unused")
    private void onFrame(long request, MemorySegment pixels, int width, int height, int stride) {
        try {
            callback.onFrame(request, pixels, width, height, stride);
        } catch (Throwable _) {
            onFailure(request);
        }
    }

    @SuppressWarnings("unused")
    private void onSubtitle(long request, int selection, int index, int result) {
        try {
            callback.onSubtitle(request, selection, index, result);
        } catch (Throwable _) {
            onFailure(request);
        }
    }

    @SuppressWarnings("unused")
    private void onFailure(long request, int result, int category, int status) {
        onFailure(request);
    }

    private void onFailure(long request) {
        try {
            callback.onFailure(request);
        } catch (Throwable _) {
        }
    }

    private static RuntimeException invocationFailure(Throwable failure) {
        return switch (failure) {
            case RuntimeException exception -> exception;
            case Error error -> throw error;
            default -> new IllegalStateException(null, failure);
        };
    }

    int load(MemorySegment options) {
        try {
            return (int) load.invokeExact(segment, options);
        } catch (Throwable e) {
            throw invocationFailure(e);
        }
    }

    int control(int command, double value) {
        try {
            return (int) control.invokeExact(segment, command, value);
        } catch (Throwable e) {
            throw invocationFailure(e);
        }
    }

    int resize(int width, int height, boolean zoomed) {
        try {
            return (int) resize.invokeExact(segment, width, height, zoomed ? 1 : 0);
        } catch (Throwable e) {
            throw invocationFailure(e);
        }
    }

    int selectSubtitle(int index, int selection) {
        try {
            return (int) selectSubtitle.invokeExact(segment, index, selection);
        } catch (Throwable e) {
            throw invocationFailure(e);
        }
    }

    @Override
    public void close() {
        try {
            if (segment != null) {
                destroy.invokeExact(segment);
                segment = null;
            }
            if (callbackArena.scope().isAlive()) {
                callbackArena.close();
            }
        } catch (Throwable e) {
            throw invocationFailure(e);
        }
    }

    interface NativeCallback {
        void onState(long request, PlayerStatus status);

        void onFrame(long request, MemorySegment pixels, int width, int height, int stride);

        void onSubtitle(long request, int selection, int index, int result);

        void onFailure(long request);
    }
}