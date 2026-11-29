package org.application.shikiapp.shared.utils.player.ui

import androidx.compose.ui.node.ModifierNodeElement
import org.application.shikiapp.shared.utils.ui.VideoPlayerController

internal data class VideoFrameElement(val controller: VideoPlayerController) : ModifierNodeElement<VideoFrameNode>() {
    override fun create() = VideoFrameNode(controller)
    override fun update(node: VideoFrameNode) = node.setController(controller)
}
