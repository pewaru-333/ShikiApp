package org.application.shikiapp.shared.screens

import androidx.compose.animation.AnimatedContent
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.foundation.*
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.*
import androidx.compose.foundation.lazy.grid.*
import androidx.compose.foundation.pager.HorizontalPager
import androidx.compose.foundation.pager.rememberPagerState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.*
import androidx.compose.material3.pulltorefresh.PullToRefreshBox
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.util.fastForEach
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import kotlinx.coroutines.flow.collectLatest
import kotlinx.coroutines.flow.drop
import kotlinx.coroutines.launch
import org.application.shikiapp.shared.di.Preferences
import org.application.shikiapp.shared.models.states.UserRateState
import org.application.shikiapp.shared.models.states.UserRateUiEvent
import org.application.shikiapp.shared.models.states.rememberRateState
import org.application.shikiapp.shared.models.ui.UserRate
import org.application.shikiapp.shared.models.viewModels.UserRateViewModel
import org.application.shikiapp.shared.network.response.RatesResponse
import org.application.shikiapp.shared.ui.templates.*
import org.application.shikiapp.shared.ui.theme.Icons
import org.application.shikiapp.shared.utils.enums.LinkedType
import org.application.shikiapp.shared.utils.enums.OrderRates
import org.application.shikiapp.shared.utils.enums.WatchStatus
import org.application.shikiapp.shared.utils.enums.WindowSize
import org.application.shikiapp.shared.utils.navigation.Screen
import org.application.shikiapp.shared.utils.rememberToastState
import org.application.shikiapp.shared.utils.ui.IWindowSize
import org.application.shikiapp.shared.utils.ui.rememberWindowSize
import org.application.shikiapp.shared.utils.viewModel
import org.jetbrains.compose.resources.stringResource
import shikiapp.composeapp.generated.resources.*

@Composable
fun UserRates(onNavigate: (Screen) -> Unit, onBack: () -> Unit) {
    val windowSize = rememberWindowSize()
    val toast = rememberToastState()

    val model = viewModel(::UserRateViewModel)
    val response by model.response.collectAsStateWithLifecycle()
    val ratesState by model.ratesState.collectAsStateWithLifecycle()

    val scope = rememberCoroutineScope()
    val pagerState = rememberPagerState(
        initialPage = Preferences.userRatesStartWatchStatus.value.ordinal,
        pageCount = WatchStatus.entries::size
    )

    val rateState = rememberRateState()
    val newRate by model.newRate.collectAsStateWithLifecycle()
    val ratesResult by model.rates.collectAsStateWithLifecycle()
    val [freshState, rates] = ratesResult
    (val search, val order, val direction) = freshState

    val type by model.type.collectAsStateWithLifecycle()
    val [listStates, gridStates] = key(type, search, order, direction) {
        val lists = WatchStatus.entries.map { rememberLazyListState() }
        val grids = WatchStatus.entries.map { rememberLazyGridState() }
        lists to grids
    }

    LaunchedEffect(Unit) {
        snapshotFlow { type }
            .drop(1)
            .collect {
                pagerState.requestScrollToPage(Preferences.userRatesStartWatchStatus.value.ordinal)
            }
    }

    LaunchedEffect(model.rateUiEvent) {
        model.rateUiEvent.collectLatest { event ->
            when (event) {
                UserRateUiEvent.Error -> toast.onShow(Res.string.text_error)

                is UserRateUiEvent.IncrementStart -> rateState.onIncrementStart(event.rateId)
                UserRateUiEvent.IncrementFinish -> rateState.onIncrementFinish()

                is UserRateUiEvent.UpdateStart -> rateState.onUpdateStart(event.rateId)
                UserRateUiEvent.UpdateFinish -> rateState.onUpdateFinish()

                is UserRateUiEvent.DeleteStart -> rateState.onDeleteStart(event.rateId)
                UserRateUiEvent.DeleteFinish -> rateState.onDeleteFinish()
            }
        }
    }

    when (response) {
        RatesResponse.Unlogged -> UnloggedScreen(onNavigate)
        RatesResponse.Error -> ErrorScreen(model::loadRates, if (!model.editable) onBack else null)
        is RatesResponse.Success, RatesResponse.Loading, RatesResponse.NoAccess -> {
            PullToRefreshBox(ratesState.isRefreshing, model::reload, Modifier.safeDrawingPadding()) {
                ScaffoldSearchBar(
                    search = ratesState.search,
                    onSearch = model::setSearch,
                    showSearchField = response is RatesResponse.Success,
                    navigationIcon = { if (!model.editable) NavigationIcon(onBack) },
                    actions = {
                        if (model.editable && response is RatesResponse.Success) {
                            FilledIconToggleButton(
                                checked = type == LinkedType.ANIME,
                                onCheckedChange = { model.setLinkedType(LinkedType.ANIME) },
                                content = { VectorIcon(Icons.Anime) }
                            )
                            FilledIconToggleButton(
                                checked = type == LinkedType.MANGA,
                                onCheckedChange = { model.setLinkedType(LinkedType.MANGA) },
                                content = { VectorIcon(Icons.Manga) }
                            )
                        }
                    }
                ) {
                    when (response) {
                        is RatesResponse.Loading -> LoadingScreen()
                        is RatesResponse.NoAccess -> Box(Modifier.fillMaxSize(), Alignment.Center) {
                            Text(stringResource(Res.string.text_profile_closed))
                        }

                        else -> Column {
                            PrimaryScrollableTabRow(pagerState.currentPage, edgePadding = 8.dp) {
                                WatchStatus.entries.fastForEach { status ->
                                    Tab(
                                        selected = pagerState.targetPage == status.ordinal,
                                        onClick = { scope.launch { pagerState.animateScrollToPage(status.ordinal) } },
                                        text = {
                                            Text(
                                                text = buildString {
                                                    append(stringResource(type.getWatchStatusTitle(status)))

                                                    if (Preferences.showUserRateListSize.value) {
                                                        rates[status]?.let {
                                                            append(" (${it.size})")
                                                        }
                                                    }
                                                }
                                            )
                                        }
                                    )
                                }
                            }

                            LazyRow(
                                contentPadding = PaddingValues(horizontal = 16.dp),
                                horizontalArrangement = Arrangement.spacedBy(8.dp)
                            ) {
                                items(OrderRates.entries, OrderRates::name) { order ->
                                    val isSelected = ratesState.order == order

                                    FilterChip(
                                        selected = isSelected,
                                        onClick = { model.onSortChanged(order) },
                                        label = {
                                            Text(
                                                text = stringResource(
                                                    resource = if (type == LinkedType.ANIME) order.title
                                                    else order.titleManga ?: order.title
                                                )
                                            )
                                        },
                                        leadingIcon = {
                                            if (isSelected) {
                                                VectorIcon(ratesState.direction.icon)
                                            }
                                        }
                                    )
                                }
                            }

                            HorizontalPager(pagerState, Modifier.weight(1f)) { page ->
                                UserRateList(
                                    rates = rates[WatchStatus.entries[page]] ?: emptyList(),
                                    listState = listStates[page],
                                    gridState = gridStates[page],
                                    type = type,
                                    getRate = model::getRate,
                                    editable = model.editable,
                                    windowSize = windowSize,
                                    rateState = rateState,
                                    increment = model::increment,
                                    onNavigate = onNavigate
                                )
                            }
                        }
                    }
                }
            }
        }
    }

    if (ratesState.showDialog) {
        DialogEditRate(
            state = newRate,
            type = type,
            isExists = true,
            onEvent = model::onEvent,
            onUpdate = model::update,
            onDelete = model::delete,
            onDismiss = model::toggleDialog
        )
    }
}

@Composable
private fun UnloggedScreen(onNavigate: (Screen) -> Unit) =
    Box(
        contentAlignment = Alignment.Center,
        modifier = Modifier
            .fillMaxSize()
            .padding(8.dp, 16.dp)
    ) {
        Column(
            horizontalAlignment = Alignment.CenterHorizontally,
            verticalArrangement = Arrangement.spacedBy(8.dp)
        ) {
            VectorIcon(Icons.ProfileOff, Modifier.size(96.dp))
            Text(
                text = stringResource(Res.string.text_login_to_modify_lists),
                textAlign = TextAlign.Center,
                style = MaterialTheme.typography.bodyLarge
            )
            FilledTonalButton(
                onClick = { onNavigate(Screen.Profile) },
                content = {
                    Text(stringResource(Res.string.text_to_profile))
                    VectorIcon(Icons.KeyboardArrowRight)
                }
            )
        }
    }

@Composable
private fun Progress(rate: UserRate, type: LinkedType, editable: Boolean, rateState: UserRateState, onIncrement: (Long) -> Unit) {
    val isIncrementing = rateState.isIncrementing(rate.id)

    val current = if (type == LinkedType.ANIME) rate.episodes else rate.chapters
    val maximum = (if (type == LinkedType.ANIME) rate.fullEpisodes else rate.fullChapters)
        .toIntOrNull()
        ?.takeIf { it > 0 }

    val progressValue = if (maximum == null) 0f else (current.toFloat() / maximum).coerceIn(0f, 1f)
    val progressText = buildString {
        append("$current / ${maximum ?: "?"}")
        if (type == LinkedType.ANIME && rate.episodesAired != null) {
            append(" (${rate.episodesAired})")
        }
    }

    Column {
        Row(Modifier.fillMaxWidth(), Arrangement.spacedBy(4.dp), Alignment.CenterVertically) {
            Text(
                modifier = Modifier.weight(1f),
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
                text = stringResource(if (type == LinkedType.ANIME) Res.string.text_episodes else Res.string.text_rate_chapters),
                style = MaterialTheme.typography.bodySmall
            )

            Text(
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
                text = progressText,
                style = MaterialTheme.typography.bodySmall.copy(
                    fontWeight = FontWeight.Bold
                )
            )
        }

        Spacer(Modifier.height(4.dp))

        Row(Modifier, Arrangement.spacedBy(8.dp), Alignment.CenterVertically) {
            LinearProgressIndicator(
                progress = { progressValue },
                drawStopIndicator = {},
                modifier = Modifier
                    .weight(1f)
                    .height(8.dp)
                    .clip(CircleShape)
            )

            if (editable && WatchStatus.WATCHING.name.equals(rate.status, true)) {
                AnimatedContent(isIncrementing) {
                    if (it) {
                        CircularProgressIndicator(Modifier.size(32.dp))
                    } else {
                        FilledTonalIconButton(
                            modifier = Modifier.size(32.dp),
                            enabled = maximum == null || current < maximum,
                            onClick = { onIncrement(rate.id) },
                            content = { VectorIcon(Icons.Add) }
                        )
                    }
                }
            }
        }
    }
}

@Composable
private fun RateChip(
    text: String,
    modifier: Modifier = Modifier,
    containerColor: Color = MaterialTheme.colorScheme.surfaceContainerHighest,
    contentColor: Color = MaterialTheme.colorScheme.onSurfaceVariant,
    leadingContent: (@Composable () -> Unit)? = null
) = Surface(modifier, RoundedCornerShape(6.dp), containerColor, contentColor) {
    Row(Modifier.padding(6.dp, 4.dp), Arrangement.spacedBy(4.dp), Alignment.CenterVertically) {
        leadingContent?.invoke()

        Text(
            text = text,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
            fontWeight = FontWeight.Medium,
            style = MaterialTheme.typography.labelSmall
        )
    }
}

@Composable
private fun UserRateCard(
    rate: UserRate,
    type: LinkedType,
    editable: Boolean,
    rateState: UserRateState,
    modifier: Modifier = Modifier,
    onGetRate: (UserRate) -> Unit,
    onIncrement: (Long) -> Unit,
    onNavigate: (Screen) -> Unit
) = Box(modifier.fillMaxWidth()) {
    Row(
        horizontalArrangement = Arrangement.spacedBy(12.dp),
        modifier = Modifier
            .fillMaxWidth()
            .height(IntrinsicSize.Min)
            .combinedClickable(
                enabled = !rateState.isEditing(rate.id),
                onClick = { onNavigate(type.navigateTo(rate.contentId)) },
                onLongClick = if (editable) { { onGetRate(rate) } } else null
            )
            .padding(12.dp)
    ) {
        AnimatedAsyncImage(
            model = rate.poster,
            contentScale = ContentScale.Crop,
            modifier = Modifier
                .width(110.dp)
                .aspectRatio(2f / 3f)
                .clip(MaterialTheme.shapes.medium)
                .border((0.5).dp, MaterialTheme.colorScheme.onSurface, MaterialTheme.shapes.medium)
        )

        Column(
            modifier = Modifier
                .weight(1f)
                .fillMaxHeight()
        ) {
            Text(
                text = rate.title,
                fontWeight = FontWeight.SemiBold,
                lineHeight = 22.sp,
                maxLines = 2,
                overflow = TextOverflow.Ellipsis,
                style = MaterialTheme.typography.titleMedium
            )

            Spacer(Modifier.height(6.dp))

            val darkTheme = MaterialTheme.colorScheme.surface.luminance() < 0.5f
            Row(
                horizontalArrangement = Arrangement.spacedBy(4.dp),
                verticalAlignment = Alignment.CenterVertically
            ) {
                RateChip(stringResource(rate.kindString))

                if (rate.score > 0) {
                    val starColor = if (darkTheme) Color(0xFFE5B94E) else Color(0xFFD4A017)

                    RateChip(
                        text = rate.scoreString,
                        containerColor = if (darkTheme) Color(0xFF423719) else Color(0xFFFFF0CD),
                        contentColor = if (darkTheme) Color(0xFFF4D58A) else Color(0xFF705300),
                        leadingContent = { VectorIcon(Icons.Star, Modifier.size(12.dp), starColor) }
                    )
                }
            }

            if (rate.rewatchExists) {
                Spacer(Modifier.height(4.dp))

                RateChip(
                    containerColor = if (darkTheme) Color(0xFF393047) else Color(0xFFE9E2F4),
                    contentColor = if (darkTheme) Color(0xFFD9C9EF) else Color(0xFF55466F),
                    text = stringResource(
                        formatArgs = arrayOf(rate.rewatches),
                        resource = when (rate.kindEnum.linkedType) {
                            LinkedType.ANIME -> Res.string.text_rewatches_format
                            else -> Res.string.text_rereading_format
                        }
                    )
                )
            }

            Spacer(
                modifier = Modifier
                    .weight(1f)
                    .heightIn(min = 8.dp)
            )

            Progress(rate, type, editable, rateState, onIncrement)
        }
    }

    AnimatedVisibility(rateState.isEditing(rate.id), Modifier.matchParentSize(), fadeIn(), fadeOut()) {
        Box(
            content = { CircularProgressIndicator(color = MaterialTheme.colorScheme.onPrimary) },
            contentAlignment = Alignment.Center,
            modifier = Modifier
                .fillMaxSize()
                .background(MaterialTheme.colorScheme.scrim.copy(alpha = 0.3f))
                .clickable(false) { /* Отключение клика по карточке под загрузкой */ },
        )
    }
}

@Composable
private fun UserRateList(
    rates: List<UserRate>,
    rateState: UserRateState,
    listState: LazyListState,
    gridState: LazyGridState,
    getRate: (UserRate) -> Unit,
    type: LinkedType,
    editable: Boolean,
    windowSize: IWindowSize,
    increment: (Long) -> Unit,
    onNavigate: (Screen) -> Unit
) = when {
    rates.isEmpty() -> Box(
        contentAlignment = Alignment.Center,
        modifier = Modifier
            .fillMaxSize()
            .verticalScroll(rememberScrollState())
    ) {
        Text(
            text = stringResource(Res.string.text_empty),
            color = MaterialTheme.colorScheme.onSurfaceVariant
        )
    }

    windowSize.isCompact -> LazyColumn(Modifier.fillMaxSize(), listState) {
        items(rates, UserRate::id) { rate ->
            UserRateCard(
                rate = rate,
                type = type,
                editable = editable,
                rateState = rateState,
                onNavigate = onNavigate,
                onGetRate = getRate,
                onIncrement = increment
            )

            if (rate.id != rates.last().id) {
                HorizontalDivider(Modifier.padding(horizontal = 12.dp))
            }
        }
    }

    else -> {
        val minSize = when (windowSize.windowSize) {
            WindowSize.MEDIUM -> 220.dp
            else -> 300.dp
        }

        LazyVerticalGrid(
            columns = GridCells.Adaptive(minSize),
            modifier = Modifier.fillMaxSize(),
            state = gridState,
            contentPadding = PaddingValues(16.dp),
            horizontalArrangement = Arrangement.spacedBy(16.dp),
            verticalArrangement = Arrangement.spacedBy(16.dp)
        ) {
            items(rates, UserRate::id) { rate ->
                Card(
                    shape = MaterialTheme.shapes.medium,
                    elevation = CardDefaults.cardElevation(2.dp),
                    colors = CardDefaults.cardColors(
                        containerColor = MaterialTheme.colorScheme.surfaceContainerLow
                    )
                ) {
                    UserRateCard(
                        rate = rate,
                        type = type,
                        editable = editable,
                        rateState = rateState,
                        onNavigate = onNavigate,
                        onGetRate = getRate,
                        onIncrement = increment
                    )
                }
            }
        }
    }
}