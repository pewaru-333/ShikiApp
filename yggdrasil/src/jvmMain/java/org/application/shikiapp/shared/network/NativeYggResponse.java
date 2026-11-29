package org.application.shikiapp.shared.network;

import static java.lang.foreign.MemoryLayout.PathElement.groupElement;
import static java.lang.foreign.ValueLayout.ADDRESS;
import static java.lang.foreign.ValueLayout.JAVA_BYTE;
import static java.lang.foreign.ValueLayout.JAVA_LONG;

import java.io.IOException;
import java.lang.foreign.MemoryLayout;
import java.lang.foreign.MemorySegment;

public record NativeYggResponse(int statusCode, String headersJson, byte[] body) {
    private static final MemoryLayout LAYOUT = MemoryLayout.structLayout(
            JAVA_LONG.withName("statusCode"),
            ADDRESS.withName("headers"),
            ADDRESS.withName("body"),
            JAVA_LONG.withName("bodyLen"),
            ADDRESS.withName("error")
    );

    private static final long STATUS = LAYOUT.byteOffset(groupElement("statusCode"));
    private static final long HEADERS = LAYOUT.byteOffset(groupElement("headers"));
    private static final long BODY = LAYOUT.byteOffset(groupElement("body"));
    private static final long BODY_LENGTH = LAYOUT.byteOffset(groupElement("bodyLen"));
    private static final long ERROR = LAYOUT.byteOffset(groupElement("error"));

    static NativeYggResponse read(MemorySegment pointer) throws IOException {
        MemorySegment response = pointer.reinterpret(LAYOUT.byteSize());
        String error = readString(response.get(ADDRESS, ERROR));
        if (error != null && !error.isBlank()) {
            throw new IOException(error);
        }

        long length = response.get(JAVA_LONG, BODY_LENGTH);
        MemorySegment body = response.get(ADDRESS, BODY);
        if (length < 0 || length > Integer.MAX_VALUE || (length > 0 && body.address() == 0)) {
            throw new IOException("Invalid Yggdrasil response body");
        }

        String headers = readString(response.get(ADDRESS, HEADERS));
        return new NativeYggResponse(
                (int) response.get(JAVA_LONG, STATUS),
                headers == null ? "" : headers,
                length == 0 ? new byte[0] : body.reinterpret(length).toArray(JAVA_BYTE)
        );
    }

    static String readString(MemorySegment pointer) {
        return pointer.address() == 0 ? null : pointer.reinterpret(Long.MAX_VALUE).getString(0);
    }
}
