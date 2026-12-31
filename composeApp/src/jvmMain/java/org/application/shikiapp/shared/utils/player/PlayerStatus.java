package org.application.shikiapp.shared.utils.player;

import static java.lang.foreign.ValueLayout.JAVA_DOUBLE;
import static java.lang.foreign.ValueLayout.JAVA_INT;
import static java.lang.foreign.ValueLayout.JAVA_LONG;

import java.lang.foreign.MemorySegment;
import java.lang.foreign.MemoryLayout;
import java.lang.foreign.StructLayout;

public record PlayerStatus(
        int opened,
        int error,
        int ended,
        int playbackState,
        double position,
        double duration,
        int width,
        int height,
        double buffered,
        double speed,
        long seekId,
        int audioIndex
) {
    public static final StructLayout LAYOUT = MemoryLayout.structLayout(
            JAVA_INT.withName("opened"),
            MemoryLayout.paddingLayout(4),
            JAVA_INT.withName("ended"),
            JAVA_INT.withName("playbackState"),
            JAVA_DOUBLE.withName("position"),
            JAVA_DOUBLE.withName("duration"),
            JAVA_INT.withName("width"),
            JAVA_INT.withName("height"),
            JAVA_DOUBLE.withName("buffered"),
            JAVA_DOUBLE.withName("speed"),
            JAVA_LONG.withName("seekId"),
            JAVA_INT.withName("audioIndex"),
            MemoryLayout.paddingLayout(4)
    );

    static PlayerStatus read(MemorySegment pointer) {
        if (pointer.address() == 0) {
            throw new IllegalArgumentException();
        }

        MemorySegment value = pointer.reinterpret(LAYOUT.byteSize());
        return new PlayerStatus(
                value.get(JAVA_INT, 0),
                0,
                value.get(JAVA_INT, 8),
                value.get(JAVA_INT, 12),
                value.get(JAVA_DOUBLE, 16),
                value.get(JAVA_DOUBLE, 24),
                value.get(JAVA_INT, 32),
                value.get(JAVA_INT, 36),
                value.get(JAVA_DOUBLE, 40),
                value.get(JAVA_DOUBLE, 48),
                value.get(JAVA_LONG, 56),
                value.get(JAVA_INT, 64)
        );
    }
}
