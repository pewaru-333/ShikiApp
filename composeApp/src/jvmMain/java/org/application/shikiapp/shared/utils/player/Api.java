package org.application.shikiapp.shared.utils.player;

import static java.lang.foreign.ValueLayout.ADDRESS;
import static java.lang.foreign.ValueLayout.JAVA_DOUBLE;
import static java.lang.foreign.ValueLayout.JAVA_INT;
import static java.lang.foreign.ValueLayout.JAVA_LONG;

import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.Linker;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.SymbolLookup;
import java.lang.invoke.MethodHandle;
import java.lang.invoke.MethodHandles;
import java.util.Objects;

final class Api implements AutoCloseable {
    private static final int E_FAIL = 0x80004005;
    private final SymbolLookup library;
    private final Arena callbackArena;
    private final NativeCallback callback;
    private final MethodHandle destroy, load, control, resize, subtitle;
    private final Linker linker = Linker.nativeLinker();
    private final ThreadLocal<Boolean> callbackActive = ThreadLocal.withInitial(() -> false);
    private MemorySegment segment;

    Api(String path, NativeCallback callback) {
        this.callback = Objects.requireNonNull(callback);
        callbackArena = Arena.ofShared();

        try {
            library = SymbolLookup.libraryLookup(path, Arena.global());

            MethodHandle create = function("create", FunctionDescriptor.of(ADDRESS));
            MethodHandle setCallbacks = function("set_callbacks", FunctionDescriptor.ofVoid(ADDRESS, ADDRESS, ADDRESS, ADDRESS, ADDRESS));

            destroy = function("destroy", FunctionDescriptor.ofVoid(ADDRESS));
            load = function("load", FunctionDescriptor.of(JAVA_INT, ADDRESS, ADDRESS, ADDRESS, ADDRESS, JAVA_INT, JAVA_INT, JAVA_INT, JAVA_LONG, JAVA_DOUBLE, JAVA_DOUBLE, JAVA_DOUBLE));
            control = function("control", FunctionDescriptor.of(JAVA_INT, ADDRESS, JAVA_INT, JAVA_DOUBLE));
            resize = function("resize", FunctionDescriptor.of(JAVA_INT, ADDRESS, JAVA_INT, JAVA_INT, JAVA_INT));
            subtitle = function("subtitle_select", FunctionDescriptor.of(JAVA_INT, ADDRESS, JAVA_INT, JAVA_INT));

            MemorySegment stateCallback = upcall("onState", FunctionDescriptor.ofVoid(JAVA_LONG, ADDRESS));
            MemorySegment frameCallback = upcall("onFrame", FunctionDescriptor.ofVoid(JAVA_LONG, ADDRESS, JAVA_INT, JAVA_INT, JAVA_INT));
            MemorySegment subtitleCallback = upcall("onSubtitle", FunctionDescriptor.ofVoid(JAVA_LONG, JAVA_INT, JAVA_INT, JAVA_INT));
            MemorySegment errorCallback = upcall("onError", FunctionDescriptor.ofVoid(JAVA_LONG, JAVA_INT));

            MemorySegment created = (MemorySegment) create.invokeExact();
            if (created.address() == 0) throw new IllegalStateException();
            segment = created;
            setCallbacks.invokeExact(segment, stateCallback, frameCallback, subtitleCallback, errorCallback);
        } catch (Throwable failure) {
            try {
                close();
            } catch (RuntimeException | Error cleanupFailure) {
                failure.addSuppressed(cleanupFailure);
            }
            throw invocationFailure(failure);
        }
    }

    private MethodHandle function(String name, FunctionDescriptor descriptor) {
        return linker.downcallHandle(library.findOrThrow(name), descriptor);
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
            boolean previous = callbackActive.get();
            callbackActive.set(true);
            try {
                callback.onState(request, PlayerStatus.read(status));
            } finally {
                callbackActive.set(previous);
            }
        } catch (Throwable ignored) {
            onError(request, E_FAIL);
        }
    }

    @SuppressWarnings("unused")
    private void onFrame(long request, MemorySegment pixels, int width, int height, int stride) {
        try {
            boolean previous = callbackActive.get();
            callbackActive.set(true);
            try {
                callback.onFrame(request, pixels, width, height, stride);
            } finally {
                callbackActive.set(previous);
            }
        } catch (Throwable ignored) {
            onError(request, E_FAIL);
        }
    }

    @SuppressWarnings("unused")
    private void onSubtitle(long request, int selection, int index, int result) {
        try {
            boolean previous = callbackActive.get();
            callbackActive.set(true);
            try {
                callback.onSubtitle(request, selection, index, result);
            } finally {
                callbackActive.set(previous);
            }
        } catch (Throwable ignored) {
            onError(request, E_FAIL);
        }
    }

    @SuppressWarnings("SameParameterValue")
    private void onError(long request, int result) {
        try {
            boolean previous = callbackActive.get();
            callbackActive.set(true);
            try {
                callback.onError(request, result);
            } finally {
                callbackActive.set(previous);
            }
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

    boolean isInCallback() {
        return callbackActive.get();
    }

    int load(
            String url,
            String headers,
            String subtitles,
            int audio,
            int index,
            int selection,
            long request,
            double position,
            double volume,
            double speed
    ) {
        try (Arena arena = Arena.ofConfined()) {
            return (int) load.invokeExact(
                    segment,
                    arena.allocateFrom(url),
                    arena.allocateFrom(headers),
                    arena.allocateFrom(subtitles),
                    audio,
                    index,
                    selection,
                    request,
                    position,
                    volume,
                    speed
            );
        } catch (Throwable failure) {
            throw invocationFailure(failure);
        }
    }

    int control(int command, double value) {
        try {
            return (int) control.invokeExact(segment, command, value);
        } catch (Throwable failure) {
            throw invocationFailure(failure);
        }
    }

    int resize(int width, int height, boolean zoomed) {
        int zoom = zoomed ? 1 : 0;
        try {
            return (int) resize.invokeExact(segment, width, height, zoom);
        } catch (Throwable failure) {
            throw invocationFailure(failure);
        }
    }

    int selectSubtitle(int index, int selection) {
        try {
            return (int) subtitle.invokeExact(segment, index, selection);
        } catch (Throwable failure) {
            throw invocationFailure(failure);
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
        } catch (Throwable failure) {
            throw invocationFailure(failure);
        }
    }

    interface NativeCallback {
        void onState(long request, PlayerStatus status);

        void onFrame(long request, MemorySegment pixels, int width, int height, int stride);

        void onSubtitle(long request, int selection, int index, int result);

        void onError(long request, int result);
    }
}
