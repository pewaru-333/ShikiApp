@file:OptIn(ExperimentalMaterial3Api::class)

package org.application.shikiapp.shared.screens

import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.LazyListState
import androidx.compose.foundation.lazy.grid.rememberLazyGridState
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.lazy.staggeredgrid.rememberLazyStaggeredGridState
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.paging.LoadState
import androidx.paging.compose.LazyPagingItems
import androidx.paging.compose.collectAsLazyPagingItems
import androidx.paging.compose.itemKey
import kotlinx.coroutines.flow.collectLatest
import kotlinx.coroutines.flow.receiveAsFlow
import org.application.shikiapp.shared.di.Preferences
import org.application.shikiapp.shared.events.ContentDetailEvent
import org.application.shikiapp.shared.models.states.BaseDialogState
import org.application.shikiapp.shared.models.states.ClubState
import org.application.shikiapp.shared.models.states.showContent
import org.application.shikiapp.shared.models.ui.Club
import org.application.shikiapp.shared.models.ui.list.BasicContent
import org.application.shikiapp.shared.models.ui.list.News
import org.application.shikiapp.shared.models.ui.list.asSource
import org.application.shikiapp.shared.models.viewModels.ClubViewModel
import org.application.shikiapp.shared.ui.templates.*
import org.application.shikiapp.shared.ui.theme.Icons
import org.application.shikiapp.shared.utils.extensions.toContentLarge
import org.application.shikiapp.shared.utils.navigation.Screen
import org.application.shikiapp.shared.utils.rememberToastState
import org.application.shikiapp.shared.utils.ui.rememberWindowSize
import org.application.shikiapp.shared.utils.viewModel
import org.jetbrains.compose.resources.stringResource
import shikiapp.composeapp.generated.resources.*

@Composable
fun ClubScreen(onNavigate: (Screen) -> Unit, onBack: () -> Unit) {
    val model = viewModel(::ClubViewModel)
    val response by model.response.collectAsStateWithLifecycle()
    val state by model.state.collectAsStateWithLifecycle()
    val content = model.content.collectAsLazyPagingItems()
    val topicsListState = rememberLazyListState()

    val toast = rememberToastState()

    AnimatedScreen(response, model::loadData) { club ->
        ClubView(club, state, content, model::onEvent, onNavigate, onBack)

        AnimatedDialogScreen(
            isVisible = state.dialogState == BaseDialogState.Club.Topics,
            title = stringResource(Res.string.text_topics),
            onHide = { model.onEvent(ContentDetailEvent.ToggleDialog(null)) },
            content = { values ->
                ClubTopics(
                    list = model.topics.collectAsLazyPagingItems(),
                    listState = topicsListState,
                    onOpenTopic = { onNavigate(Screen.NewsDetail(it)) },
                    modifier = Modifier.padding(values)
                )
            }
        )
    }

    LaunchedEffect(model.messages) {
        model.messages.receiveAsFlow().collectLatest {
            toast.onShow(it.asString())
        }
    }
}

@Composable
private fun ClubView(
    club: Club,
    state: ClubState,
    content: LazyPagingItems<BasicContent>,
    onEvent: (ContentDetailEvent) -> Unit,
    onNavigate: (Screen) -> Unit,
    onBack: () -> Unit
) {
    var galleryInfo by remember { mutableStateOf(emptyList<String>() to 0) }

    Scaffold(
        topBar = {
            TopAppBar(
                title = {},
                navigationIcon = { NavigationIcon(onBack) },
                actions = {
                    IconButton(
                        onClick = { onEvent(ContentDetailEvent.ToggleDialog(BaseDialogState.Club.Topics)) },
                        content = { Icon(Icons.List, stringResource(Res.string.text_topics)) }
                    )

                    IconButton(
                        onClick = { onEvent(ContentDetailEvent.ToggleDialog(BaseDialogState.Sheet)) },
                        content = { VectorIcon(Icons.MoreVertical) }
                    )
                }
            )
        }
    ) { values ->
        LazyColumn(contentPadding = values.toContentLarge()) {
            item {
                ClubProfileHeader(club.name, club.image) {
                    onEvent(ContentDetailEvent.ToggleDialog(BaseDialogState.Poster))
                }
            }

            item {
                Spacer(Modifier.height(24.dp))
            }

            item {
                MenuItems(BaseDialogState.Club.Menu.items, BaseDialogState.Club.Menu::title) {
                    onEvent(ContentDetailEvent.ToggleDialog(it))
                }
            }

            if (club.description.isNotEmpty()) {
                item {
                    Spacer(Modifier.height(24.dp))
                }

                about(Res.string.text_description, club.description) { images, index ->
                    galleryInfo = images.map { it.fullUrl ?: it.previewUrl } to index
                }
            }
        }
    }

    val [imageUrls, initialIndex] = galleryInfo

    DialogImages(
        images = imageUrls,
        initialIndex = initialIndex,
        isVisible = imageUrls.isNotEmpty(),
        onClose = { galleryInfo = emptyList<String>() to 0 }
    )

    Content(
        list = content,
        menu = state.dialogState,
        isVisible = state.showContent,
        onNavigate = onNavigate,
        onOpenImage = { url ->
            if (!url.isNullOrBlank()) {
                onEvent(ContentDetailEvent.ToggleDialog(BaseDialogState.Club.Image(url)))
            }
        },
        onHide = {
            onEvent(
                ContentDetailEvent.ToggleDialog(
                    dialogState = if (state.dialogState == BaseDialogState.Club.Menu.CLUBS) BaseDialogState.Sheet
                    else null
                )
            )
        }
    )

    DialogPoster(
        link = club.image.orEmpty(),
        isVisible = state.dialogState is BaseDialogState.Poster,
        onClose = { onEvent(ContentDetailEvent.ToggleDialog(null)) }
    )

    DialogImage(
        link = (state.dialogState as? BaseDialogState.Club.Image)?.url,
        onClose = { onEvent(ContentDetailEvent.ToggleDialog(BaseDialogState.Club.Menu.IMAGES)) }
    )

    if (state.dialogState is BaseDialogState.Sheet) {
        BottomSheet(state, onEvent)
    }
}

@Composable
private fun ClubTopics(
    list: LazyPagingItems<News>,
    listState: LazyListState,
    onOpenTopic: (Long) -> Unit,
    modifier: Modifier = Modifier
) = Box(modifier.fillMaxSize(), Alignment.Center) {
    if (list.itemCount == 0) {
        when (list.loadState.refresh) {
            is LoadState.Loading -> LoadingScreen()
            is LoadState.Error -> ErrorScreen(list::retry)
            is LoadState.NotLoading -> Text(stringResource(Res.string.text_empty))
        }
    } else {
        LazyColumn(Modifier.fillMaxSize(), listState) {
            items(list.itemCount, list.itemKey(News::id)) { index ->
                list[index]?.let { (val id, val title, val date, val author, val commentsCount) ->
                    ListItem(
                        onClick = { onOpenTopic(id) },
                        content = {
                            Text(
                                text = title,
                                maxLines = 2,
                                overflow = TextOverflow.Ellipsis
                            )
                        },
                        supportingContent = {
                            Text(
                                text = "$author · $date",
                                maxLines = 1,
                                overflow = TextOverflow.Ellipsis
                            )
                        },
                        trailingContent = {
                            Row(
                                horizontalArrangement = Arrangement.spacedBy(4.dp),
                                verticalAlignment = Alignment.CenterVertically
                            ) {
                                VectorIcon(Icons.Comments, Modifier.size(16.dp))
                                Text(commentsCount.toString())
                            }
                        }
                    )
                }
            }

            when (list.loadState.append) {
                is LoadState.Loading -> item { LoadingScreen() }
                is LoadState.Error -> item { ErrorScreen(list::retry) }
                else -> Unit
            }
        }
    }
}

@Composable
private fun ClubProfileHeader(name: String, image: String?, onOpenPoster: () -> Unit) =
    Row(Modifier.fillMaxWidth(), Arrangement.spacedBy(16.dp), Alignment.CenterVertically) {
        CircleBorderedImage(image, onOpenPoster)
        Text(
            text = name,
            modifier = Modifier.weight(1f, false),
            maxLines = 2,
            overflow = TextOverflow.Ellipsis,
            style = MaterialTheme.typography.headlineSmall.copy(
                fontWeight = FontWeight.Bold
            )
        )
    }

@Composable
private fun Content(
    list: LazyPagingItems<BasicContent>,
    menu: BaseDialogState?,
    isVisible: Boolean,
    isCompactWindow: Boolean = rememberWindowSize().isCompact,
    onNavigate: (Screen) -> Unit,
    onOpenImage: (String?) -> Unit,
    onHide: () -> Unit
) {
    var lastMenu by remember { mutableStateOf(menu) }
    if (menu != null) {
        lastMenu = menu
    }

    val targetMenu = lastMenu as? BaseDialogState.Club.Menu
    val shouldShow = isVisible && targetMenu != null || lastMenu as? BaseDialogState.Club.Image != null

    val title = targetMenu?.let { stringResource(it.title) }.orEmpty()

    val listStates = BaseDialogState.Club.Menu.entries.associateWith { rememberLazyListState() }
    val gridStates = BaseDialogState.Club.Menu.entries.associateWith { rememberLazyGridState() }
    val staggeredGridState = rememberLazyStaggeredGridState()

    AnimatedDialogScreen(shouldShow, title, onHide) { padding ->
        if (targetMenu != null) {
            ContentList(
                source = list.asSource(BasicContent::id),
                mode = targetMenu.viewType,
                contentPadding = padding,
                listState = listStates.getValue(targetMenu),
                gridState = gridStates.getValue(targetMenu),
                staggeredGridState = staggeredGridState,
                isCompactWindow = isCompactWindow,
                onImageClick = onOpenImage,
                onItemClick = { id, _ -> onNavigate(targetMenu.navigateTo(id)) }
            )
        }
    }
}

@Composable
private fun BottomSheet(state: ClubState, onEvent: (ContentDetailEvent) -> Unit) =
    ModalBottomSheet(
        onDismissRequest = { onEvent(ContentDetailEvent.ToggleDialog(null)) },
        contentWindowInsets = { WindowInsets.systemBars }
    ) {
        val colors = ListItemDefaults.colors(
            containerColor = BottomSheetDefaults.ContainerColor,
            headlineColor = contentColorFor(BottomSheetDefaults.ContainerColor),
            leadingIconColor = contentColorFor(BottomSheetDefaults.ContainerColor)
        )

        ListItem(
            colors = colors,
            verticalAlignment = Alignment.CenterVertically,
            content = { Text(stringResource(Res.string.text_clubs)) },
            leadingContent = { VectorIcon(Icons.Clubs) },
            onClick = { onEvent(ContentDetailEvent.ToggleDialog(BaseDialogState.Club.Menu.CLUBS)) }
        )

        if (Preferences.token != null) {
            val isMember = state.isMember

            ListItem(
                colors = colors,
                enabled = !state.isChangingMembership,
                verticalAlignment = Alignment.CenterVertically,
                content = { Text(stringResource(if (isMember) Res.string.text_leave_club else Res.string.text_join_club)) },
                leadingContent = { VectorIcon(if (isMember) Icons.Close else Icons.Check) },
                onClick = {
                    onEvent(
                        if (isMember) ContentDetailEvent.Club.LeaveClub
                        else ContentDetailEvent.Club.JoinClub
                    )
                }
            )
        }
    }