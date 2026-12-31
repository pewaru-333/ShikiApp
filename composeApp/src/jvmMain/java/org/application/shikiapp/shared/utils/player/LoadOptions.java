package org.application.shikiapp.shared.utils.player;

import static java.lang.foreign.MemoryLayout.PathElement.groupElement;
import static java.lang.foreign.ValueLayout.ADDRESS;
import static java.lang.foreign.ValueLayout.JAVA_DOUBLE;
import static java.lang.foreign.ValueLayout.JAVA_INT;
import static java.lang.foreign.ValueLayout.JAVA_LONG;

import org.application.shikiapp.shared.models.ui.AudioTrack;
import org.application.shikiapp.shared.models.ui.SubtitleTrack;

import java.lang.foreign.Arena;
import java.lang.foreign.MemoryLayout;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.StructLayout;
import java.net.URI;
import java.util.List;
import java.util.Map;

final class LoadOptions {
    private static final StructLayout HEADER = MemoryLayout.structLayout(ADDRESS, ADDRESS);
    static final StructLayout LAYOUT = MemoryLayout.structLayout(
            JAVA_INT.withName("size"),
            JAVA_INT.withName("format"),
            ADDRESS.withName("url"),
            ADDRESS.withName("headers"),
            ADDRESS.withName("subtitles"),
            ADDRESS.withName("audioName"),
            ADDRESS.withName("audioLanguage"),
            JAVA_DOUBLE.withName("position"),
            JAVA_DOUBLE.withName("volume"),
            JAVA_DOUBLE.withName("speed"),
            JAVA_LONG.withName("request"),
            JAVA_INT.withName("headerCount"),
            JAVA_INT.withName("subtitleCount"),
            JAVA_INT.withName("audioIndex"),
            JAVA_INT.withName("subtitleIndex"),
            JAVA_INT.withName("selection"),
            JAVA_INT.withName("playWhenReady")
    );

    private LoadOptions() {}

    static MemorySegment allocate(Arena arena, String url, DesktopPlayer.Options options, long request, int subtitle) {
        MemorySegment data = arena.allocate(LAYOUT);
        AudioTrack audio = options.audioTrack();
        int format = switch (options.format()) {
            case null -> 0;
            case HLS -> 1;
            case DASH -> 2;
            case MP4 -> 3;
        };

        data.set(JAVA_INT, offset("size"), (int) LAYOUT.byteSize());
        data.set(JAVA_INT, offset("format"), format);
        data.set(ADDRESS, offset("url"), arena.allocateFrom(url));
        data.set(ADDRESS, offset("headers"), headers(arena, options.headers()));
        data.set(ADDRESS, offset("subtitles"), subtitles(arena, url, options.subtitles()));
        if (audio != null) {
            data.set(ADDRESS, offset("audioName"), arena.allocateFrom(audio.getName()));
            data.set(ADDRESS, offset("audioLanguage"), arena.allocateFrom(audio.getLanguage()));
        }
        data.set(JAVA_DOUBLE, offset("position"), options.position());
        data.set(JAVA_DOUBLE, offset("volume"), options.volume());
        data.set(JAVA_DOUBLE, offset("speed"), options.speed());
        data.set(JAVA_LONG, offset("request"), request);
        data.set(JAVA_INT, offset("headerCount"), options.headers().size());
        data.set(JAVA_INT, offset("subtitleCount"), options.subtitles().size());
        data.set(JAVA_INT, offset("audioIndex"), audio == null ? -1 : audio.getIndex());
        data.set(JAVA_INT, offset("subtitleIndex"), subtitle);
        data.set(JAVA_INT, offset("selection"), 1);
        data.set(JAVA_INT, offset("playWhenReady"), options.playWhenReady() ? 1 : 0);
        return data;
    }

    private static long offset(String name) {
        return LAYOUT.byteOffset(groupElement(name));
    }

    private static MemorySegment headers(Arena arena, Map<String, String> headers) {
        if (headers.isEmpty()) return MemorySegment.NULL;

        MemorySegment data = arena.allocate(HEADER, headers.size());
        long index = 0;
        for (var entry : headers.entrySet()) {
            data.setAtIndex(ADDRESS, index++, arena.allocateFrom(entry.getKey()));
            data.setAtIndex(ADDRESS, index++, arena.allocateFrom(entry.getValue()));
        }
        return data;
    }

    private static MemorySegment subtitles(Arena arena, String url, List<SubtitleTrack> tracks) {
        if (tracks.isEmpty()) return MemorySegment.NULL;

        URI source = URI.create(url);
        MemorySegment data = arena.allocate(ADDRESS, tracks.size());
        for (int i = 0; i < tracks.size(); i++) {
            String target = tracks.get(i).getUrl();
            if (target.isBlank()) continue;

            try {
                data.setAtIndex(ADDRESS, i, arena.allocateFrom(source.resolve(target).toString()));
            } catch (IllegalArgumentException _) {
                data.setAtIndex(ADDRESS, i, MemorySegment.NULL);
            }
        }
        return data;
    }
}
