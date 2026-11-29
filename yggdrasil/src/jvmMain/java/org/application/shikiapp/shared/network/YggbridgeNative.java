package org.application.shikiapp.shared.network;

import static java.lang.foreign.ValueLayout.ADDRESS;
import static java.lang.foreign.ValueLayout.JAVA_BYTE;
import static java.lang.foreign.ValueLayout.JAVA_INT;
import static java.lang.foreign.ValueLayout.JAVA_LONG;

import java.io.IOException;
import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.Linker;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.SymbolLookup;
import java.lang.invoke.MethodHandle;
import java.nio.file.Path;

public final class YggbridgeNative {
    private static final Linker LINKER = Linker.nativeLinker();

    private final MethodHandle start;
    private final MethodHandle stop;
    private final MethodHandle startProxy;
    private final MethodHandle proxyPort;
    private final MethodHandle stopProxy;
    private final MethodHandle isStarted;
    private final MethodHandle address;
    private final MethodHandle privateKeyPem;
    private final MethodHandle request;
    private final MethodHandle freeString;
    private final MethodHandle freeResponse;

    public YggbridgeNative(Path path) {
        SymbolLookup library = SymbolLookup.libraryLookup(path, Arena.global());
        FunctionDescriptor stringResult = FunctionDescriptor.of(ADDRESS);
        FunctionDescriptor intResult = FunctionDescriptor.of(JAVA_INT);
        FunctionDescriptor free = FunctionDescriptor.ofVoid(ADDRESS);

        start = function(library, "YggStart", FunctionDescriptor.of(ADDRESS, ADDRESS, ADDRESS));
        stop = function(library, "YggStop", stringResult);
        startProxy = function(library, "YggStartProxy", stringResult);
        proxyPort = function(library, "YggProxyPort", intResult);
        stopProxy = function(library, "YggStopProxy", stringResult);
        isStarted = function(library, "YggIsStarted", intResult);
        address = function(library, "YggAddress", stringResult);
        privateKeyPem = function(library, "YggPrivateKeyPEM", stringResult);
        request = function(library, "YggRequest", FunctionDescriptor.of(ADDRESS, ADDRESS, ADDRESS, ADDRESS, ADDRESS, JAVA_LONG, JAVA_LONG));
        freeString = function(library, "YggFreeString", free);
        freeResponse = function(library, "YggFreeResponse", free);
    }

    public String start(String peersJson, String savedPrivateKeyPem) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment result = (MemorySegment) start.invokeExact(arena.allocateFrom(peersJson), arena.allocateFrom(savedPrivateKeyPem));
            return consumeString(result);
        } catch (Throwable failure) {
            throw invocationFailure(failure);
        }
    }

    public String stop() {
        return callString(stop);
    }

    public String startProxy() {
        return callString(startProxy);
    }

    public int proxyPort() {
        return callInt(proxyPort);
    }

    public String stopProxy() {
        return callString(stopProxy);
    }

    public boolean isStarted() {
        return callInt(isStarted) != 0;
    }

    public String address() {
        return callString(address);
    }

    public String privateKeyPem() {
        return callString(privateKeyPem);
    }

    public NativeYggResponse request(String method, String url, String headersJson, byte[] body, long timeoutMillis) throws IOException {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment bodyPointer = body.length == 0
                    ? MemorySegment.NULL
                    : arena.allocateFrom(JAVA_BYTE, body);

            MemorySegment response = (MemorySegment) request.invokeExact(
                    arena.allocateFrom(method),
                    arena.allocateFrom(url),
                    arena.allocateFrom(headersJson),
                    bodyPointer,
                    (long) body.length,
                    timeoutMillis
            );

            if (response.address() == 0) {
                throw new IOException();
            }

            try {
                return NativeYggResponse.read(response);
            } finally {
                freeResponse.invokeExact(response);
            }
        } catch (IOException failure) {
            throw failure;
        } catch (Throwable failure) {
            throw invocationFailure(failure);
        }
    }

    private String callString(MethodHandle function) {
        try {
            return consumeString((MemorySegment) function.invokeExact());
        } catch (Throwable failure) {
            throw invocationFailure(failure);
        }
    }

    private String consumeString(MemorySegment value) throws Throwable {
        if (value.address() == 0) {
            return null;
        }

        try {
            return NativeYggResponse.readString(value);
        } finally {
            freeString.invokeExact(value);
        }
    }

    private static int callInt(MethodHandle function) {
        try {
            return (int) function.invokeExact();
        } catch (Throwable failure) {
            throw invocationFailure(failure);
        }
    }

    private static MethodHandle function(SymbolLookup library, String name, FunctionDescriptor descriptor) {
        return LINKER.downcallHandle(library.findOrThrow(name), descriptor);
    }

    private static RuntimeException invocationFailure(Throwable failure) {
        return switch (failure) {
            case RuntimeException exception -> exception;
            case Error error -> throw error;
            default -> new IllegalStateException(failure);
        };
    }
}
