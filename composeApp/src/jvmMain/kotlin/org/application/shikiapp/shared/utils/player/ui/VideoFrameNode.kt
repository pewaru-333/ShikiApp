package org.application.shikiapp.shared.utils.player.ui

import androidx.compose.animation.core.Animatable
import androidx.compose.animation.core.FastOutSlowInEasing
import androidx.compose.animation.core.tween
import androidx.compose.runtime.snapshotFlow
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.drawscope.ContentDrawScope
import androidx.compose.ui.graphics.drawscope.drawIntoCanvas
import androidx.compose.ui.graphics.skiaCanvas
import androidx.compose.ui.node.DrawModifierNode
import androidx.compose.ui.node.invalidateDraw
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.collectLatest
import kotlinx.coroutines.flow.onSubscription
import kotlinx.coroutines.launch
import org.application.shikiapp.shared.utils.ui.VideoPlayerController
import org.jetbrains.skia.Rect
import org.jetbrains.skia.SamplingMode

internal class VideoFrameNode(controller: VideoPlayerController) : Modifier.Node(), DrawModifierNode {
    private val state = MutableStateFlow(controller)
    private val zoom = Animatable(if (controller.state.isZoomed) 1f else 0f)

    fun setController(controller: VideoPlayerController) {
        state.value = controller
    }

    override fun onAttach() {
        coroutineScope.launch {
            state.collectLatest { current ->
                zoom.snapTo(if (current.state.isZoomed) 1f else 0f)

                coroutineScope {
                    launch {
                        current.frames
                            .onSubscription { invalidateDraw() }
                            .collect { invalidateDraw() }
                    }

                    snapshotFlow { if (current.state.isZoomed) 1f else 0f }.collectLatest { target ->
                        if (zoom.value != target) {
                            zoom.animateTo(
                                targetValue = target,
                                animationSpec = tween(
                                    durationMillis = 300,
                                    easing = FastOutSlowInEasing
                                )
                            )
                        }
                    }
                }
            }
        }
    }

    override fun ContentDrawScope.draw() {
        drawContent()
        state.value.withImage { image ->
            if (image == null || size.width <= 0f || size.height <= 0f) return@withImage

            val fit = minOf(size.width / image.width, size.height / image.height)
            val crop = maxOf(size.width / image.width, size.height / image.height)
            val scale = fit + zoom.value * (crop - fit)
            val width = image.width * scale
            val height = image.height * scale
            val left = (size.width - width) / 2f
            val top = (size.height - height) / 2f

            drawIntoCanvas {
                it.skiaCanvas.drawImageRect(
                    image = image,
                    src = Rect.makeWH(image.width.toFloat(), image.height.toFloat()),
                    dst = Rect.makeXYWH(left, top, width, height),
                    samplingMode = SamplingMode.LINEAR,
                    paint = null,
                    strict = true
                )
            }
        }
    }
}