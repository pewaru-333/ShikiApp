package org.application.shikiapp.shared.utils.player;

import static org.application.shikiapp.shared.utils.ConstantsKt.BLANK;

import androidx.annotation.NonNull;
import androidx.annotation.Nullable;

import org.application.shikiapp.shared.events.PlayerEvent;
import org.application.shikiapp.shared.models.ui.SubtitleTrack;
import org.application.shikiapp.shared.platform.Platform;
import org.jetbrains.skia.ColorAlphaType;
import org.jetbrains.skia.ColorType;
import org.jetbrains.skia.Data;
import org.jetbrains.skia.Image;
import org.jetbrains.skia.ImageInfo;

import java.awt.EventQueue;
import java.io.File;
import java.lang.foreign.MemorySegment;
import java.net.URI;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Objects;
import java.util.concurrent.locks.ReentrantLock;

import kotlin.jvm.functions.Function1;
import kotlinx.serialization.json.JsonArray;
import kotlinx.serialization.json.JsonElement;
import kotlinx.serialization.json.JsonElementKt;
import kotlinx.serialization.json.JsonObject;

public class DesktopPlayer implements AutoCloseable, Api.NativeCallback {
    private static final int PLAY = 0;
    private static final int PAUSE = 1;
    private static final int SET_VOLUME = 2;
    private static final int SET_SPEED = 3;
    private static final int SEEK = 4;
    private static final int SELECT_AUDIO = 5;
    private static final int STATE_OPENING = 1;
    private static final int STATE_BUFFERING = 2;
    private static final int STATE_PLAYING = 3;
    private final ReentrantLock frameLock = new ReentrantLock();
    private volatile Session session;
    private volatile boolean closed;
    private Listener listener;
    private volatile Api api;
    private Image image;
    private MediaProxy proxy;
    private long nextRequest;
    private int viewportWidth = 1920;
    private int viewportHeight = 1080;
    private boolean zoomed;

    public void load(@NonNull String url) {
        dispatch(() -> {
            Session previous = session;
            Options options = listener.options();
            if (closed || session != previous) return;

            Session value = new Session(++nextRequest, options);
            session = value;
            try {
                clearFrame();

                listener.onSubtitle(null);
                if (!current(value) || value.failed) return;

                listener.onFrame();
                if (!current(value) || value.failed) return;

                URI source = URI.create(url);
                String path = source.getPath();
                List<JsonElement> subtitles = new ArrayList<>();
                Map<String, JsonElement> headers = new LinkedHashMap<>();

                for (var entry : options.headers().entrySet()) {
                    String name = entry.getKey();
                    String text = entry.getValue();
                    headers.put(name, JsonElementKt.JsonPrimitive(text));
                }

                for (var track : value.tracks) {
                    String target;
                    try {
                        target = track.getUrl().isBlank() ? BLANK : source.resolve(track.getUrl()).toString();
                    } catch (IllegalArgumentException ignored) {
                        target = BLANK;
                    }

                    subtitles.add(JsonElementKt.JsonPrimitive(target));
                }

                String requestHeaders = new JsonObject(headers).toString();
                String subtitleUrls = new JsonArray(subtitles).toString();
                boolean requestedZoom = options.zoomed();
                if (api.resize(viewportWidth, viewportHeight, requestedZoom) >= 0) {
                    zoomed = requestedZoom;
                }

                boolean isDash = path != null && path.toLowerCase(Locale.ROOT).endsWith(".mpd");
                MediaProxy nextProxy = isDash || options.headers().isEmpty() ? null : new MediaProxy(url, options.headers());
                MediaProxy previousProxy = proxy;
                proxy = nextProxy;

                int result;
                try {
                    result = api.load(
                            nextProxy == null ? url : nextProxy.getUrl(),
                            requestHeaders,
                            subtitleUrls,
                            options.audioIndex(),
                            value.subtitleIndex,
                            value.selection,
                            value.request,
                            options.position(),
                            options.volume(),
                            options.speed()
                    );
                } finally {
                    if (previousProxy != null) {
                        previousProxy.close();
                    }
                }
                if (result < 0) {
                    fail(value);
                }
            } catch (Exception e) {
                fail(value);
            }
        });
    }

    public void play() {
        control(PLAY, 0);
    }

    public void pause() {
        control(PAUSE, 0);
    }

    public void volume(float value) {
        control(SET_VOLUME, value);
    }

    public void speed(float value) {
        control(SET_SPEED, value);
    }

    public void seek(float value) {
        control(SEEK, value);
    }

    public void audio(int index) {
        control(SELECT_AUDIO, index);
    }

    private void control(int command, double value) {
        dispatch(() -> {
            Session active = session;
            if (current(active) && !active.failed) {
                int result = api.control(command, value);
                if (result < 0 && (command == PLAY || command == PAUSE)) {
                    fail(active);
                }
            }
        });
    }

    public void subtitle(int index) {
        dispatch(() -> {
            Session value = session;
            if (!current(value) || value.failed) return;
            int selected = index > 0 &&
                    index < value.tracks.size() &&
                    !value.tracks.get(index).getUrl().isBlank() ? index : 0;

            int nextSelection = value.selection + 1;
            if (api.selectSubtitle(selected, nextSelection) >= 0) {
                value.selection = nextSelection;
                value.subtitleIndex = selected;
            }
        });
    }

    public void resize(int width, int height) {
        dispatch(() -> {
            if (width <= 0 || height <= 0 || width == viewportWidth && height == viewportHeight) {
                return;
            }
            if (api.resize(width, height, zoomed) >= 0) {
                viewportWidth = width;
                viewportHeight = height;
            }
        });
    }

    public void zoom(boolean value) {
        dispatch(() -> {
            if (zoomed == value) return;
            if (api.resize(viewportWidth, viewportHeight, value) >= 0) {
                zoomed = value;
            }
        });
    }

    @Override
    public void onState(long request, PlayerStatus status) {
        Session value = session;
        if (!current(value) || value.request != request || value.failed) {
            return;
        }
        if (status.error() < 0) {
            onError(request, status.error());
            return;
        }
        synchronized (value) {
            value.pendingStatus = status;
            if (value.stateQueued) return;
            value.stateQueued = true;
        }
        EventQueue.invokeLater(() -> {
            PlayerStatus latest;
            synchronized (value) {
                latest = value.pendingStatus;
                value.pendingStatus = null;
                value.stateQueued = false;
            }
            if (!current(value) || value.failed) {
                return;
            }

            boolean ended = latest.ended() != 0;
            boolean playing = !ended && latest.playbackState() == STATE_PLAYING;
            boolean playingChanged = playing != value.wasPlaying;
            boolean newlyEnded = ended && !value.wasEnded;

            value.wasPlaying = playing;
            value.wasEnded = ended;
            listener.onState(
                    new State(
                            playing,
                            !ended && (latest.opened() == 0 || latest.playbackState() == STATE_OPENING || latest.playbackState() == STATE_BUFFERING),
                            ended,
                            (float) Math.max(0, latest.position()),
                            (float) Math.max(0, latest.duration()),
                            latest.height(),
                            (float) Math.clamp(latest.buffered(), 0, 1)
                    )
            );

            if (!current(value) || value.failed) {
                return;
            }
            if (playingChanged) {
                listener.onEvent(playing ? PlayerEvent.Play.INSTANCE : PlayerEvent.Pause.INSTANCE);
                if (!current(value) || value.failed) return;
            }
            if (newlyEnded) {
                listener.onEvent(PlayerEvent.Ended.INSTANCE);
            }
        });
    }

    @Override
    public void onFrame(long request, MemorySegment pixels, int width, int height, int stride) {
        Session value = session;
        if (
                !current(value) ||
                        value.request != request ||
                        value.failed ||
                        pixels.address() == 0 ||
                        width < 1 ||
                        width > 8192 ||
                        height < 1 ||
                        height > 8192 ||
                        stride < width * 4
        ) {
            return;
        }

        int rowBytes = width * 4;
        MemorySegment source = pixels.reinterpret((long) (height - 1) * stride + rowBytes);

        try (Data data = Data.Companion.makeUninitialized(rowBytes * height)) {
            MemorySegment target = MemorySegment.ofAddress(data.writableData()).reinterpret(rowBytes * height);
            if (stride == rowBytes) {
                target.copyFrom(source);
            } else {
                for (int row = 0; row < height; row++) {
                    MemorySegment.copy(source, (long) row * stride, target, (long) row * rowBytes, rowBytes);
                }
            }

            Image next = Image.Companion.makeRaster(new ImageInfo(width, height, ColorType.BGRA_8888, ColorAlphaType.OPAQUE), data, rowBytes);
            Image previous;
            frameLock.lock();
            try {
                if (current(value) && !value.failed) {
                    previous = image;
                    image = next;
                } else {
                    previous = next;
                }
            } finally {
                frameLock.unlock();
            }
            if (previous != null) {
                previous.close();
            }
        }
        synchronized (value) {
            if (value.frameQueued) return;
            value.frameQueued = true;
        }
        EventQueue.invokeLater(() -> {
            synchronized (value) {
                value.frameQueued = false;
            }
            if (current(value) && !value.failed) {
                listener.onFrame();
            }
        });
    }

    @Override
    public void onSubtitle(long request, int selection, int index, int result) {
        Session value = session;
        EventQueue.invokeLater(() -> {
            if (!current(value) || value.request != request || value.failed || value.selection != selection) {
                return;
            }
            if (result >= 0 && index >= 0 && (index == 0 || index < value.tracks.size())) {
                listener.onSubtitle(index > 0 ? value.tracks.get(index).getName() : null);
            }
        });
    }

    @Override
    public void onError(long request, int result) {
        Session value = session;
        EventQueue.invokeLater(() -> {
            if (current(value) && value.request == request) {
                fail(value);
            }
        });
    }

    private void dispatch(Runnable action) {
        runOnEventThread(() -> {
            if (!isInitialized()) return;
            Session value = session;
            try {
                action.run();
            } catch (Exception _) {
                fail(value);
            }
        });
    }

    private void runOnEventThread(Runnable action) {
        if (EventQueue.isDispatchThread() && !frameLock.isHeldByCurrentThread() && (api == null || !api.isInCallback())) {
            action.run();
        } else {
            EventQueue.invokeLater(action);
        }
    }

    private boolean current(Session value) {
        return !closed && value != null && session == value;
    }

    private void fail(Session value) {
        if (!current(value) || value.failed) {
            return;
        }

        value.failed = true;
        try {
            api.control(PAUSE, 0);
        } catch (RuntimeException | LinkageError _) {
        }

        try {
            closeProxy();
        } finally {
            listener.onEvent(PlayerEvent.Error.INSTANCE);
        }
    }

    public <R> R withImage(@NonNull Function1<? super Image, ? extends R> block) {
        frameLock.lock();
        try {
            return block.invoke(image);
        } finally {
            frameLock.unlock();
        }
    }

    private void clearFrame() {
        Image previous;
        frameLock.lock();
        try {
            previous = image;
            image = null;
        } finally {
            frameLock.unlock();
        }
        if (previous != null) {
            previous.close();
        }
    }

    @Override
    public void close() {
        runOnEventThread(() -> {
            if (closed) return;
            closed = true;
            session = null;
            try {
                if (api != null) {
                    if (Platform.isLinux()) {
                        Thread.startVirtualThread(api::close);
                    } else {
                        api.close();
                    }
                }
            } finally {
                try {
                    closeProxy();
                } finally {
                    clearFrame();
                }
            }
        });
    }

    private void closeProxy() {
        if (proxy != null) {
            proxy.close();
            proxy = null;
        }
    }

    public void create(Listener listener) {
        Objects.requireNonNull(listener);
        runOnEventThread(() -> {
            if (closed || api != null) {
                return;
            }

            try {
                this.listener = listener;
                api = new Api(getLibraryPath(), this);
            } catch (RuntimeException | LinkageError _) {
                listener.onEvent(PlayerEvent.Error.INSTANCE);
            }
        });
    }

    public boolean isInitialized() {
        return api != null && !closed;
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

    public record Options(
            Map<String, String> headers,
            List<SubtitleTrack> subtitles,
            @Nullable String selectedSubtitle,
            int audioIndex,
            float position,
            float volume,
            float speed,
            boolean zoomed
    ) { }

    public record State(
            boolean playing,
            boolean loading,
            boolean ended,
            float position,
            float duration,
            int height,
            float buffered
    ) { }

    public interface Listener {
        Options options();
        void onState(State value);
        void onSubtitle(@Nullable String name);
        void onEvent(PlayerEvent event);
        void onFrame();
    }

    private static final class Session {
        PlayerStatus pendingStatus;
        final List<SubtitleTrack> tracks;
        final long request;
        int subtitleIndex, selection = 1;
        boolean frameQueued, stateQueued;
        boolean wasPlaying, wasEnded;
        volatile boolean failed;

        Session(long request, Options options) {
            this.request = request;
            tracks = List.copyOf(options.subtitles());
            for (int index = 1; index < tracks.size(); index++) {
                SubtitleTrack item = tracks.get(index);
                if (item.getName().equals(options.selectedSubtitle()) && !item.getUrl().isBlank()) {
                    subtitleIndex = index;
                    break;
                }
            }
        }
    }
}
