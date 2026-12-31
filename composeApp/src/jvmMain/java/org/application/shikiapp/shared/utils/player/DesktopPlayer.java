package org.application.shikiapp.shared.utils.player;

import androidx.annotation.NonNull;
import androidx.annotation.Nullable;

import org.application.shikiapp.shared.events.PlayerEvent;
import org.application.shikiapp.shared.models.ui.AudioTrack;
import org.application.shikiapp.shared.models.ui.StreamFormat;
import org.application.shikiapp.shared.models.ui.SubtitleTrack;

import org.jetbrains.skia.ColorAlphaType;
import org.jetbrains.skia.ColorType;
import org.jetbrains.skia.Image;
import org.jetbrains.skia.ImageInfo;
import org.jetbrains.skia.Pixmap;
import org.jetbrains.skia.Surface;

import java.awt.EventQueue;
import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.util.List;
import java.util.Map;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicReference;
import java.util.function.Consumer;
import java.util.function.Function;

public final class DesktopPlayer implements AutoCloseable, Api.NativeCallback {
    private static final int MAX_FRAME_SIZE = 8192;

    private static final int TRACK_UPDATE = 0;
    private static final int SUBTITLE_SUCCESS = 0;
    private static final int SUBTITLES_EMPTY = 1;

    private final ExecutorService commands = Executors.newSingleThreadExecutor(Thread.ofPlatform().daemon().factory());
    private final Object frameLock = new Object();
    private final FramePool pool = new FramePool();

    private volatile Listener listener;
    private volatile boolean closed;
    private volatile PlaybackSession playbackSession;
    private volatile Viewport viewport = new Viewport(0, 0, false);

    private Api api;
    private long nextRequest;
    private Frame frame;

    public void create(@NonNull Listener listener) {
        runOnEventThread(() -> {
            if (closed || this.listener != null) return;
            this.listener = listener;

            commands.execute(() -> {
                if (closed) return;

                try {
                    api = new Api(this);
                } catch (RuntimeException | LinkageError _) {
                    EventQueue.invokeLater(() -> {
                        if (closed) return;

                        playbackSession = null;
                        this.listener = null;
                        listener.onEvent(PlayerEvent.Error.INSTANCE);
                    });
                }
            });
        });
    }

    public boolean isActive() {
        return !closed && listener != null;
    }

    @Override
    public void close() {
        runOnEventThread(() -> {
            if (closed) return;

            closed = true;
            playbackSession = null;
            clearFrame();

            commands.execute(() -> {
                try (pool; var _ = api) {
                    api = null;
                }
            });

            commands.shutdown();
        });
    }

    public void load(@NonNull String url) {
        dispatch(() -> {
            PlaybackSession previous = playbackSession;
            Options options = listener.options();

            if (closed || playbackSession != previous) return;

            PlaybackSession owner = new PlaybackSession(++nextRequest, options, previous);
            playbackSession = owner;

            clearFrame();
            listener.onFrame();

            if (!active(owner)) return;

            Viewport size = viewport;
            if (size.zoomed != options.zoomed()) {
                viewport = new Viewport(size.width, size.height, options.zoomed());
            }

            int subtitle = owner.pendingSubtitle;
            execute(owner, () -> load(owner, options, url, subtitle));
        });
    }

    public void stopEpisode() {
        dispatch(() -> {
            playbackSession = null;
            stopPlayback();
        });
    }

    public void play() {
        control(Command.PLAY, 0);
    }

    public void pause() {
        control(Command.PAUSE, 0);
    }

    public void volume(float value) {
        control(Command.SET_VOLUME, value);
    }

    public void speed(float value) {
        control(Command.SET_SPEED, value);
    }

    public void seek(float value) {
        control(Command.SEEK, value);
    }

    public void audio(int index) {
        control(Command.SELECT_AUDIO, index);
    }

    public void subtitle(int index) {
        if (index < 0) return;

        dispatch(owner -> {
            if (index != 0 && index >= owner.tracks.size()) return;

            owner.pendingSubtitle = index;
            int selection = ++owner.selection;

            execute(owner, () -> {
                int result = api.selectSubtitle(index, selection);
                if (result < 0) onSubtitle(owner.request, selection, index, result);
            });
        });
    }

    public void resize(int width, int height) {
        if (width <= 0 || height <= 0) return;

        dispatch(() -> updateViewport(new Viewport(width, height, viewport.zoomed)));
    }

    public void zoom(boolean zoomed) {
        dispatch(() -> updateViewport(new Viewport(viewport.width, viewport.height, zoomed)));
    }

    public <R> R withImage(@NonNull Function<? super Image, ? extends R> block) {
        Frame current;
        synchronized (frameLock) {
            current = frame;
            if (current != null) current.readers++;
        }
        if (current == null) return block.apply(null);

        try {
            return block.apply(current.image);
        } finally {
            boolean release;
            synchronized (frameLock) {
                release = --current.readers == 0 && current != frame;
            }
            if (release) {
                current.close();
            }
        }
    }

    @Override
    public void onState(long request, PlayerStatus status) {
        PlaybackSession value = playbackSession;
        if (!active(value, request)) return;

        if (value.pendingStatus.getAndSet(status) == null) {
            EventQueue.invokeLater(() -> publishState(value));
        }
    }

    @Override
    public void onFrame(long request, MemorySegment pixels, int width, int height, int stride) {
        PlaybackSession value = playbackSession;

        if (!active(value, request) || pixels.address() == 0) return;
        if (width <= 0 || width > MAX_FRAME_SIZE) return;
        if (height <= 0 || height > MAX_FRAME_SIZE) return;
        if (stride < width * 4) return;

        Image next = pool.copy(value, pixels, width, height, stride);
        if (next == null) return;

        replaceFrame(value, new Frame(next));

        if (value.frameQueued.compareAndSet(false, true)) {
            EventQueue.invokeLater(() -> {
                value.frameQueued.set(false);

                if (active(value)) {
                    listener.onFrame();
                }
            });
        }
    }

    @Override
    public void onSubtitle(long request, int selection, int index, int result) {
        PlaybackSession value = playbackSession;
        EventQueue.invokeLater(() -> {
            if (!active(value, request)) return;

            if (selection == TRACK_UPDATE && index == 0 && result == SUBTITLES_EMPTY) {
                value.pendingSubtitle = -1;
                value.activeSubtitle = 0;
                listener.onSubtitlesEmpty();
                return;
            }
            if (value.selection != selection || value.pendingSubtitle < 0) {
                return;
            }

            value.pendingSubtitle = -1;
            if (result == SUBTITLE_SUCCESS && index >= 0 && index < value.tracks.size()) {
                value.activeSubtitle = index;
            }

            int selected = value.activeSubtitle;

            listener.onSubtitle(selected == 0 ? null : value.tracks.get(selected).getName());
        });
    }

    public void onFailure(long request, int result, int category, int status) {
        onFailure(request);
    }

    private void load(PlaybackSession owner, Options options, String url, int subtitle) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment data = LoadOptions.allocate(arena, url, options, owner.request, subtitle);
            if (!active(owner) || !applyViewport(owner, viewport)) return;

            if (api.load(data) < 0) onFailure(owner.request);
        }
    }

    private void stopPlayback() {
        commands.execute(() -> {
            try {
                if (api != null) api.control(Command.STOP.id, 0);
            } catch (RuntimeException | LinkageError _) {
            } finally {
                pool.clear();
            }
        });

        clearFrame();
        listener.onFrame();
    }

    private void control(Command command, double value) {
        dispatch(owner -> {
            if (command == Command.SEEK) owner.seekId++;

            execute(owner, () -> {
                int result = api.control(command.id, value);
                if (result < 0) onFailure(owner.request);
            });
        });
    }

    private void updateViewport(Viewport next) {
        if (next.equals(viewport)) return;

        viewport = next;

        PlaybackSession owner = playbackSession;
        if (!active(owner)) return;

        execute(owner, () -> {
            if (viewport == next) applyViewport(owner, next);
        });
    }

    private boolean applyViewport(PlaybackSession owner, Viewport size) {
        if (size.width <= 0 || size.height <= 0) return true;

        int result = api.resize(size.width, size.height, size.zoomed);

        if (result < 0) onFailure(owner.request);
        return result >= 0;
    }

    private void publishState(PlaybackSession value) {
        PlayerStatus latest = value.pendingStatus.getAndSet(null);
        if (!active(value) || latest.seekId() < value.seekId) return;

        State state = State.from(latest);
        boolean playingChanged = state.playing != value.wasPlaying;
        boolean ended = state.ended && !value.wasEnded;

        value.wasPlaying = state.playing;
        value.wasEnded = state.ended;
        listener.onState(state);

        if (playingChanged && active(value)) {
            listener.onEvent(state.playing ? PlayerEvent.Play.INSTANCE : PlayerEvent.Pause.INSTANCE);
        }
        if (ended && active(value)) {
            listener.onEvent(PlayerEvent.Ended.INSTANCE);
        }
    }

    private void replaceFrame(PlaybackSession owner, Frame next) {
        Frame previous;

        synchronized (frameLock) {
            if (next == null || active(owner)) {
                previous = frame;
                frame = next;
            } else {
                previous = next;
            }

            if (previous == null || previous.readers != 0) {
                return;
            }
        }

        previous.close();
    }

    private void clearFrame() {
        replaceFrame(null, null);
    }

    @Override
    public void onFailure(long request) {
        PlaybackSession value = playbackSession;
        if (active(value, request)) EventQueue.invokeLater(() -> fail(value));
    }

    private void fail(PlaybackSession value) {
        if (!active(value)) return;

        value.failed = true;
        stopPlayback();

        if (!closed && playbackSession == value) {
            listener.onEvent(PlayerEvent.Error.INSTANCE);
        }
    }

    private boolean active(PlaybackSession value) {
        return !closed && value != null && playbackSession == value && !value.failed;
    }

    private boolean active(PlaybackSession value, long request) {
        return active(value) && value.request == request;
    }

    private void dispatch(Runnable action) {
        runOnEventThread(() -> {
            if (isActive()) action.run();
        });
    }

    private void dispatch(Consumer<PlaybackSession> action) {
        dispatch(() -> {
            PlaybackSession owner = playbackSession;
            if (active(owner)) action.accept(owner);
        });
    }

    private void execute(PlaybackSession owner, Runnable command) {
        commands.execute(() -> {
            if (api == null || !active(owner)) return;

            try {
                command.run();
            } catch (RuntimeException | LinkageError _) {
                EventQueue.invokeLater(() -> fail(owner));
            }
        });
    }

    private void runOnEventThread(Runnable action) {
        if (EventQueue.isDispatchThread()) action.run();
        else EventQueue.invokeLater(action);
    }

    public interface Listener {
        Options options();
        void onState(State value);
        void onSubtitle(@Nullable String name);
        void onSubtitlesEmpty();
        void onEvent(PlayerEvent event);
        void onFrame();
    }

    public record Options(
            @NonNull Map<String, String> headers,
            @NonNull List<SubtitleTrack> subtitles,
            @Nullable String selectedSubtitle,
            @Nullable AudioTrack audioTrack,
            boolean playWhenReady,
            @Nullable StreamFormat format,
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
            float buffered,
            float speed
    ) {
        private static final int STATE_OPENING = 1;
        private static final int STATE_BUFFERING = 2;
        private static final int STATE_PLAYING = 3;

        static State from(PlayerStatus status) {
            int playback = status.playbackState();
            boolean ended = status.ended() != 0;
            boolean playing = !ended && playback == STATE_PLAYING;
            boolean loading = !ended && (
                    status.opened() == 0 ||
                    playback == STATE_OPENING ||
                    playback == STATE_BUFFERING
            );

            return new State(
                    playing,
                    loading,
                    ended,
                    (float) Math.max(0, status.position()),
                    (float) Math.max(0, status.duration()),
                    status.height(),
                    (float) status.buffered(),
                    (float) status.speed()
            );
        }
    }

    private enum Command {
        PLAY(0),
        PAUSE(1),
        SET_VOLUME(2),
        SET_SPEED(3),
        SEEK(4),
        SELECT_AUDIO(5),
        STOP(6);

        final int id;

        Command(int id) {
            this.id = id;
        }
    }

    private record Viewport(int width, int height, boolean zoomed) { }

    private static final class PlaybackSession {
        final long request;
        final List<SubtitleTrack> tracks;
        final AtomicBoolean frameQueued = new AtomicBoolean();
        final AtomicReference<PlayerStatus> pendingStatus = new AtomicReference<>();

        long seekId;

        int pendingSubtitle, activeSubtitle;
        int selection = 1;
        boolean wasPlaying, wasEnded;
        volatile boolean failed;

        PlaybackSession(long request, Options options, PlaybackSession previous) {
            this.request = request;
            tracks = options.subtitles();

            if (previous != null && previous.tracks.equals(tracks)) {
                pendingSubtitle = previous.pendingSubtitle >= 0 ? previous.pendingSubtitle : previous.activeSubtitle;
                return;
            }

            String selected = options.selectedSubtitle();
            if (selected == null) return;

            for (int i = 1; i < tracks.size(); i++) {
                if (selected.equals(tracks.get(i).getName())) {
                    pendingSubtitle = i;
                    return;
                }
            }
        }
    }

    private static final class Frame implements AutoCloseable {
        final Image image;
        int readers;

        Frame(Image i) {
            image = i;
        }

        @Override
        public void close() {
            image.close();
        }
    }

    private final class FramePool implements AutoCloseable {
        private Surface target, buffer;
        private ImageInfo info;

        synchronized Image copy(PlaybackSession owner, MemorySegment pixels, int width, int height, int stride) {
            if (!active(owner)) return null;
            if (info == null || info.getWidth() != width || info.getHeight() != height) {
                clear();
                info = new ImageInfo(width, height, ColorType.BGRA_8888, ColorAlphaType.OPAQUE);
            }

            if (target == null) {
                target = Surface.Companion.makeRaster(info);
            }

            try (var source = Pixmap.Companion.make(info, pixels.address(), stride, null)) {
                target.writePixels(source, 0, 0);

                Surface current = target;
                target = buffer;
                buffer = current;

                return current.makeImageSnapshot();
            }
        }

        @Override
        public void close() {
            clear();
        }

        synchronized void clear() {
            try (var _ = target; var _ = buffer) {
                target = null;
                buffer = null;
                info = null;
            }
        }
    }
}
