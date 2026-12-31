package org.application.shikiapp.shared.ui.templates

import androidx.compose.animation.AnimatedContent
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.core.LinearEasing
import androidx.compose.animation.core.animate
import androidx.compose.animation.core.tween
import androidx.compose.animation.slideInHorizontally
import androidx.compose.animation.slideOutHorizontally
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.text.input.TextFieldLineLimits
import androidx.compose.foundation.text.input.TextFieldState
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.hapticfeedback.HapticFeedbackType
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.LayoutCoordinates
import androidx.compose.ui.layout.boundsInWindow
import androidx.compose.ui.layout.onPlaced
import androidx.compose.ui.platform.LocalHapticFeedback
import androidx.compose.ui.semantics.onLongClick
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardCapitalization
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.DpOffset
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.dp
import androidx.navigationevent.NavigationEventInfo
import androidx.navigationevent.compose.NavigationBackHandler
import androidx.navigationevent.compose.rememberNavigationEventState
import androidx.paging.LoadState
import androidx.paging.compose.LazyPagingItems
import androidx.paging.compose.itemKey
import org.application.shikiapp.shared.di.Preferences
import org.application.shikiapp.shared.models.ui.Comment
import org.application.shikiapp.shared.ui.theme.Icons
import org.application.shikiapp.shared.utils.extensions.flattenText
import org.application.shikiapp.shared.utils.extensions.getLastMessage
import org.application.shikiapp.shared.utils.navigation.Screen
import org.application.shikiapp.shared.utils.ui.CommentAction
import org.application.shikiapp.shared.utils.ui.CommentListState
import org.jetbrains.compose.resources.StringResource
import org.jetbrains.compose.resources.stringResource
import shikiapp.composeapp.generated.resources.*

@Composable
internal fun Comment(
    comment: Comment,
    onNavigate: (Screen) -> Unit,
    onEditClick: (() -> Unit)? = null,
    onDeleteClick: (() -> Unit)? = null,
    onReply: (() -> Unit)? = null
) {
    val canEdit = comment.canBeEdited && onEditClick != null && onDeleteClick != null
    val hasMenu = canEdit || onReply != null

    var header by remember { mutableStateOf<LayoutCoordinates?>(null) }
    var showMenu by remember { mutableStateOf(false) }
    var menuOffset by remember { mutableIntStateOf(0) }
    val inset = 8.dp
    val haptics = LocalHapticFeedback.current

    fun openPopup(pressY: Int = 0) {
        val anchor = header
        menuOffset = if (anchor == null || !anchor.isAttached || !anchor.boundsInWindow().isEmpty) 0
        else pressY - anchor.size.height

        showMenu = true
    }

    Column(
        modifier = Modifier
            .fillMaxWidth()
            .semantics {
                if (hasMenu) {
                    onLongClick {
                        openPopup()
                        true
                    }
                }
            }
            .pointerInput(hasMenu, haptics) {
                if (!hasMenu) return@pointerInput

                detectTapGestures(
                    onLongPress = {
                        haptics.performHapticFeedback(HapticFeedbackType.LongPress)
                        openPopup(it.y.toInt() - inset.roundToPx())
                    }
                )
            }
            .padding(inset, inset, inset, 12.dp)
    ) {
        Row(
            verticalAlignment = Alignment.CenterVertically,
            modifier = Modifier
                .fillMaxWidth()
                .onPlaced { header = it }
                .clip(MaterialTheme.shapes.medium)
                .combinedClickable(
                    onClick = { onNavigate(Screen.User(comment.userId)) },
                    onLongClick = if (!hasMenu) null else { { openPopup() } }
                )
                .padding(8.dp)
        ) {
            CircleContentImage(comment.userAvatar, Modifier.size(40.dp))

            Spacer(Modifier.width(12.dp))

            Column(Modifier.weight(1f)) {
                Text(
                    text = comment.userNickname,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                    color = MaterialTheme.colorScheme.onSurface,
                    style = MaterialTheme.typography.titleMedium
                )
                Text(
                    text = comment.createdAt,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    style = MaterialTheme.typography.bodySmall
                )
            }

            Row(horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                if (comment.isOfftopic) {
                    Surface(
                        color = MaterialTheme.colorScheme.tertiaryContainer,
                        shape = MaterialTheme.shapes.extraSmall
                    ) {
                        Text(
                            text = stringResource(Res.string.text_offtopic),
                            color = MaterialTheme.colorScheme.onTertiaryContainer,
                            style = MaterialTheme.typography.labelSmall,
                            modifier = Modifier.padding(6.dp, 2.dp)
                        )
                    }
                }

                comment.type?.let {
                    Surface(
                        color = MaterialTheme.colorScheme.secondaryContainer,
                        shape = MaterialTheme.shapes.extraSmall
                    ) {
                        Text(
                            text = it,
                            color = MaterialTheme.colorScheme.onSecondaryContainer,
                            style = MaterialTheme.typography.labelSmall,
                            modifier = Modifier.padding(6.dp, 2.dp)
                        )
                    }
                }
            }
        }

        Box(Modifier.offset { IntOffset(0, menuOffset) }) {
            DropdownMenuPopup(
                expanded = showMenu,
                onDismissRequest = { showMenu = false },
                popupPositionProvider = MenuDefaults.rememberDropdownMenuPopupPositionProvider(
                    dropdownMenuAnchorPosition = MenuAnchorPosition.Below,
                    offset = DpOffset(12.dp, 0.dp)
                ),
                content = {
                    val count = if (onReply == null) 2
                    else if (canEdit) 3
                    else 1

                    @Composable
                    fun LocalDropdownMenuItem(
                        text: StringResource,
                        leadingIcon: ImageVector,
                        shape: MenuItemShapes,
                        onClick: () -> Unit
                    ) {
                        DropdownMenuItem(
                            shape = shape.shape,
                            text = { Text(stringResource(text)) },
                            leadingIcon = { VectorIcon(leadingIcon) },
                            onClick = {
                                showMenu = false
                                onClick()
                            }
                        )
                    }

                    DropdownMenuGroup(
                        shapes = MenuDefaults.groupShape(0, 1),
                        containerColor = MenuDefaults.groupVibrantContainerColor
                    ) {
                        if (onReply != null) {
                            LocalDropdownMenuItem(
                                text = Res.string.text_reply,
                                leadingIcon = Icons.Reply,
                                shape = MenuDefaults.itemShape(0, count),
                                onClick = onReply
                            )
                        }

                        if (canEdit) {
                            LocalDropdownMenuItem(
                                text = Res.string.text_change,
                                leadingIcon = Icons.Edit,
                                shape = MenuDefaults.itemShape(count - 2, count),
                                onClick = onEditClick
                            )
                            LocalDropdownMenuItem(
                                text = Res.string.text_delete,
                                leadingIcon = Icons.Trash,
                                shape = MenuDefaults.itemShape(count - 1, count),
                                onClick = onDeleteClick
                            )
                        }
                    }
                }
            )
        }

        Box(
            content = { HtmlContent(comment.commentContent) },
            modifier = Modifier.padding(
                start = 8.dp,
                top = 4.dp,
                end = 8.dp
            )
        )
    }
}

@Composable
internal fun CommentError(visible: Boolean, onDismiss: () -> Unit, trigger: Long = 0L) =
    AnimatedVisibility(visible) {
        var progress by remember { mutableFloatStateOf(0f) }

        LaunchedEffect(visible, trigger) {
            if (!visible) return@LaunchedEffect

            animate(
                initialValue = 0f,
                targetValue = 1f,
                animationSpec = tween(durationMillis = 3000, easing = LinearEasing),
                block = { value, _ -> progress = value }
            )
            onDismiss()
        }

        Column(
            modifier = Modifier
                .fillMaxWidth()
                .padding(bottom = 8.dp)
                .background(MaterialTheme.colorScheme.errorContainer)
        ) {
            Row(
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                verticalAlignment = Alignment.CenterVertically,
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(16.dp, 8.dp)
            ) {
                VectorIcon(
                    imageVector = Icons.Close,
                    tint = MaterialTheme.colorScheme.onErrorContainer
                )
                Text(
                    text = stringResource(Res.string.text_error_comment_create),
                    color = MaterialTheme.colorScheme.onErrorContainer,
                    style = MaterialTheme.typography.labelMedium
                )
            }
            LinearProgressIndicator(
                progress = { progress },
                modifier = Modifier.fillMaxWidth(),
                color = MaterialTheme.colorScheme.error,
                trackColor = MaterialTheme.colorScheme.error.copy(alpha = 0.15f)
            )
        }
    }

@Composable
internal fun CommentInput(
    input: TextFieldState,
    focusRequester: FocusRequester,
    action: CommentAction?,
    isSending: Boolean,
    isOfftopic: Boolean = false,
    onToggleOfftopic: (() -> Unit)? = null,
    onCancel: (() -> Unit)? = null,
    onSend: () -> Unit
) {
    AnimatedContent(action) { current ->
        if (current == null) return@AnimatedContent

        Row(
            verticalAlignment = Alignment.CenterVertically,
            modifier = Modifier
                .fillMaxWidth()
                .padding(bottom = 8.dp)
                .clip(RoundedCornerShape(16.dp))
                .background(MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.5f))
                .padding(12.dp, 6.dp)
        ) {
            VectorIcon(
                imageVector = if (current is CommentAction.Edit) Icons.Edit else Icons.Reply,
                tint = MaterialTheme.colorScheme.primary,
                modifier = Modifier.size(16.dp)
            )

            Spacer(Modifier.width(8.dp))

            Text(
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
                modifier = Modifier.weight(1f),
                color = MaterialTheme.colorScheme.primary,
                style = MaterialTheme.typography.labelMedium,
                text = when (current) {
                    is CommentAction.Edit -> stringResource(Res.string.text_editing)
                    is CommentAction.Reply -> stringResource(Res.string.text_reply_to, current.comment.userNickname)
                }
            )
            if (onCancel != null) {
                IconButton(
                    modifier = Modifier.size(24.dp),
                    enabled = !isSending,
                    onClick = onCancel,
                    content = { VectorIcon(Icons.Close) }
                )
            }
        }
    }

    Row(
        modifier = Modifier.fillMaxWidth(),
        verticalAlignment = Alignment.Bottom
    ) {
        BasicTextField(
            state = input,
            readOnly = isSending,
            lineLimits = TextFieldLineLimits.MultiLine(maxHeightInLines = 5),
            keyboardOptions = KeyboardOptions(
                capitalization = KeyboardCapitalization.Sentences,
                imeAction = ImeAction.Default
            ),
            textStyle = MaterialTheme.typography.bodyLarge.copy(
                color = MaterialTheme.colorScheme.onSurface
            ),
            modifier = Modifier
                .weight(1f)
                .focusRequester(focusRequester),
            decorator = { innerTextField ->
                Row(
                    verticalAlignment = Alignment.Bottom,
                    modifier = Modifier
                        .fillMaxWidth()
                        .clip(RoundedCornerShape(24.dp))
                        .background(MaterialTheme.colorScheme.surfaceVariant)
                ) {
                    Box(
                        modifier = Modifier
                            .weight(1f)
                            .padding(16.dp, 12.dp, 8.dp, 12.dp)
                    ) {
                        if (input.text.isEmpty()) {
                            Text(
                                text = stringResource(Res.string.text_enter_message),
                                style = MaterialTheme.typography.bodyLarge,
                                color = MaterialTheme.colorScheme.onSurfaceVariant.copy(alpha = 0.6f)
                            )
                        }
                        innerTextField()
                    }

                    if (onToggleOfftopic != null) {
                        Text(
                            text = stringResource(Res.string.text_offtopic),
                            fontWeight = FontWeight.Bold,
                            style = MaterialTheme.typography.labelSmall,
                            color = if (isOfftopic) MaterialTheme.colorScheme.tertiary
                            else MaterialTheme.colorScheme.onSurfaceVariant.copy(alpha = 0.5f),
                            modifier = Modifier
                                .padding(end = 12.dp, bottom = 12.dp)
                                .clip(RoundedCornerShape(8.dp))
                                .clickable(enabled = !isSending, onClick = onToggleOfftopic)
                                .padding(4.dp)
                        )
                    }
                }
            }
        )

        Spacer(Modifier.width(8.dp))

        FilledIconButton(
            onClick = onSend,
            enabled = !isSending && input.text.isNotBlank(),
            modifier = Modifier.size(48.dp),
            shape = CircleShape,
            colors = IconButtonDefaults.filledIconButtonColors(
                disabledContainerColor = MaterialTheme.colorScheme.surfaceVariant,
                disabledContentColor = MaterialTheme.colorScheme.onSurfaceVariant
            )
        ) {
            if (isSending) {
                CircularProgressIndicator(
                    modifier = Modifier.size(20.dp),
                    strokeWidth = 2.dp,
                    color = LocalContentColor.current
                )
            } else {
                VectorIcon(if (action is CommentAction.Edit) Icons.Check else Icons.Send)
            }
        }
    }
}

@Composable
fun Comments(
    state: CommentListState,
    list: LazyPagingItems<Comment> = state.comments,
    isVisible: Boolean,
    isSending: Boolean,
    canSend: Boolean = true,
    onHide: () -> Unit,
    onNavigate: (Screen) -> Unit,
    onCreateComment: (String, Boolean) -> Unit,
    onUpdateComment: (Long, String, Boolean) -> Unit,
    onDeleteComment: (Long) -> Unit
) = AnimatedVisibility(
    visible = isVisible,
    enter = slideInHorizontally { it },
    exit = slideOutHorizontally { it }
) {
    NavigationBackHandler(
        state = rememberNavigationEventState(NavigationEventInfo.None),
        isBackEnabled = isVisible,
        onBackCompleted = onHide
    )

    val canShow = list.loadState.refresh !is LoadState.Error && Preferences.token != null && canSend
    val action = state.action
    var deleteComment by remember { mutableStateOf<Comment?>(null) }

    Box(
        contentAlignment = Alignment.CenterEnd,
        modifier = Modifier
            .fillMaxSize()
            .background(Color.Black.copy(alpha = 0.4f))
            .clickable(enabled = false) {}
    ) {
        Scaffold(
            modifier = Modifier
                .fillMaxHeight()
                .widthIn(max = 480.dp)
                .fillMaxWidth(),
            topBar = {
                TopAppBar(
                    title = { Text(stringResource(Res.string.text_comments)) },
                    navigationIcon = { NavigationIcon(onHide) },
                    actions = { IconButton(state::refresh) { VectorIcon(Icons.Refresh) } }
                )
            }
        ) { values ->
            Column(
                modifier = Modifier
                    .fillMaxSize()
                    .padding(values)
                    .consumeWindowInsets(values)
                    .imePadding()
            ) {
                Box(Modifier.weight(1f)) {
                    LazyColumn(
                        state = state.listState,
                        modifier = Modifier.fillMaxSize(),
                        verticalArrangement = Arrangement.Top,
                        reverseLayout = true
                    ) {
                        items(list.itemCount, list.itemKey(Comment::id)) { index ->
                            list[index]?.let { comment ->
                                Comment(
                                    comment = comment,
                                    onNavigate = onNavigate,
                                    onDeleteClick = { deleteComment = comment },
                                    onEditClick = if (!canShow || isSending) null else {
                                        { state.setAction(CommentAction.Edit(comment)) }
                                    },
                                    onReply = if (!canShow || isSending) null else {
                                        { state.setAction(CommentAction.Reply(comment)) }
                                    }
                                )

                                if (index < list.itemCount - 1) {
                                    HorizontalDivider()
                                }
                            }
                        }

                        when (list.loadState.append) {
                            is LoadState.Loading -> item { LoadingScreen() }
                            is LoadState.Error -> item { ErrorScreen(list::retry) }
                            else -> Unit
                        }
                    }

                    if (list.loadState.refresh is LoadState.Loading && list.itemCount == 0) {
                        LoadingScreen(Modifier.background(MaterialTheme.colorScheme.surface))
                    } else if (list.loadState.refresh is LoadState.Error && list.itemCount == 0) {
                        ErrorScreen(list::retry)
                    } else if (list.itemCount == 0) {
                        Box(Modifier.fillMaxSize(), Alignment.Center) {
                            Text(stringResource(Res.string.text_empty))
                        }
                    }
                }

                if (canShow) {
                    HorizontalDivider()

                    Column(
                        modifier = Modifier
                            .fillMaxWidth()
                            .background(MaterialTheme.colorScheme.surface)
                            .padding(8.dp)
                    ) {
                        CommentError(
                            visible = state.errorTrigger > 0L,
                            onDismiss = state::hideError,
                            trigger = state.errorTrigger
                        )

                        CommentInput(
                            input = state.textFieldState,
                            focusRequester = state.focusRequester,
                            action = action,
                            isSending = isSending,
                            isOfftopic = state.isOfftopic,
                            onToggleOfftopic = { state.isOfftopic = !state.isOfftopic },
                            onCancel = { state.setAction(null) },
                            onSend = {
                                val text = state.textFieldState.text.toString()
                                when (action) {
                                    is CommentAction.Edit -> onUpdateComment(action.comment.id, text, state.isOfftopic != action.comment.isOfftopic)
                                    is CommentAction.Reply -> onCreateComment(action.comment.replyBody(text), state.isOfftopic)
                                    null -> onCreateComment(text, state.isOfftopic)
                                }
                            }
                        )
                    }
                }
            }
        }
    }

    deleteComment?.let { (val id, val commentContent) ->
        AlertDialog(
            onDismissRequest = { deleteComment = null },
            text = {
                Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    Text(stringResource(Res.string.text_sure_to_delete_comment))
                    val content = commentContent.orEmpty()
                    val preview = content.flattenText().ifBlank { content.getLastMessage().asComposableString() }

                    if (preview.isNotBlank()) {
                        Text(
                            maxLines = 5,
                            text = preview,
                            fontStyle = FontStyle.Italic,
                            style = MaterialTheme.typography.bodyLarge
                        )
                    }
                }
            },
            dismissButton = {
                TextButton(
                    content = { Text(stringResource(Res.string.text_dismiss)) },
                    onClick = { deleteComment = null }
                )
            },
            confirmButton = {
                TextButton(
                    content = { Text(stringResource(Res.string.text_confirm)) },
                    onClick = {
                        onDeleteComment(id)
                        deleteComment = null
                    }
                )
            }
        )
    }
}