package org.application.shikiapp.shared.screens

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import org.application.shikiapp.shared.di.Preferences
import org.application.shikiapp.shared.models.ui.Comment
import org.application.shikiapp.shared.models.viewModels.CommentThreadViewModel
import org.application.shikiapp.shared.ui.templates.*
import org.application.shikiapp.shared.utils.navigation.Screen
import org.application.shikiapp.shared.utils.ui.CommentAction
import org.application.shikiapp.shared.utils.viewModel
import org.jetbrains.compose.resources.stringResource
import shikiapp.composeapp.generated.resources.*

@Composable
fun CommentThreadScreen(onNavigate: (Screen) -> Unit, onBack: () -> Unit) {
    val model = viewModel(::CommentThreadViewModel)
    val state by model.state.collectAsStateWithLifecycle()
    val listState = rememberLazyListState()
    val focusRequester = remember(::FocusRequester)
    val loggedIn by remember(Preferences::isLoggedInFlow).collectAsStateWithLifecycle(
        initialValue = remember { Preferences.token != null }
    )

    Scaffold(
        modifier = Modifier.imePadding(),
        topBar = {
            TopAppBar(
                title = { Text(stringResource(Res.string.text_comment_thread)) },
                navigationIcon = { NavigationIcon(onBack) },
                actions = {
                    state.topicId?.let { id ->
                        TextButton(
                            onClick = { onNavigate(Screen.NewsDetail(id)) },
                            content = { Text(stringResource(Res.string.text_topic)) }
                        )
                    }
                }
            )
        },
        bottomBar = {
            if (loggedIn) {
                state.replyUser?.let { replier ->
                    Column(Modifier.navigationBarsPadding()) {
                        HorizontalDivider()

                        Column(
                            modifier = Modifier
                                .fillMaxWidth()
                                .background(MaterialTheme.colorScheme.surface)
                                .padding(8.dp)
                        ) {
                            CommentError(state.sendFailed, model::hideError)
                            CommentInput(
                                input = model.input,
                                focusRequester = focusRequester,
                                action = remember(replier) { CommentAction.Reply(replier) },
                                isSending = state.sending,
                                onSend = model::send
                            )
                        }
                    }
                }
            }
        }
    ) { padding ->
        Box(
            modifier = Modifier
                .padding(padding)
                .fillMaxSize()
        ) {
            AnimatedScreen(state.response, model::retry) { root ->
                val answers = state.answers
                var headerHeight by remember { mutableIntStateOf(0) }

                state.scrollTo?.let { id ->
                    LaunchedEffect(id, answers, headerHeight) {
                        if (id != root.id) {
                            val index = answers.indexOfFirst { it.id == id }
                            if (index < 0) return@LaunchedEffect

                            listState.requestScrollToItem(index + 2, -headerHeight)
                            if (headerHeight == 0) return@LaunchedEffect
                        }

                        model.onScrolled(id)
                    }
                }

                @Composable
                fun ThreadComment(comment: Comment) {
                    val highlighted = comment.id == model.commentId && comment.id != root.id

                    Column(
                        modifier = if (!highlighted) Modifier
                        else Modifier.background(MaterialTheme.colorScheme.surfaceContainerHigh)
                    ) {
                        Comment(
                            comment = comment,
                            onNavigate = onNavigate,
                            onReply = if (!loggedIn || state.sending) null else {
                                {
                                    model.replyTo(comment)
                                    focusRequester.requestFocus()
                                }
                            }
                        )
                        HorizontalDivider()
                    }
                }

                LazyColumn(Modifier.fillMaxSize(), listState) {
                    item(key = root.id) { ThreadComment(root) }

                    if (answers.isNotEmpty() || state.hasMore) {
                        stickyHeader {
                            TextStickyHeader(
                                text = stringResource(Res.string.text_replies),
                                modifier = Modifier.onSizeChanged { headerHeight = it.height }
                            )
                        }
                    }

                    items(answers, Comment::id) { ThreadComment(it) }

                    if (state.hasMore) {
                        item {
                            Box(
                                contentAlignment = Alignment.Center,
                                modifier = Modifier
                                    .fillMaxWidth()
                                    .padding(8.dp)
                            ) {
                                if (state.loadingMore) {
                                    CircularProgressIndicator(Modifier.size(24.dp))
                                } else {
                                    TextButton(model::loadMore) {
                                        Text(stringResource(if (state.loadFailed) Res.string.text_try_again else Res.string.text_more_replies))
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}