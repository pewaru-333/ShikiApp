package org.application.shikiapp.shared.models.ui.list

import androidx.paging.LoadState
import androidx.paging.compose.LazyPagingItems
import androidx.paging.compose.itemKey

enum class ContentViewType {
    LIST_ITEM,
    ADAPTIVE_ITEM,
    GRID_ITEM_SMALL,
    STAGGERED_GRID_ITEM_IMAGES
}

class ContentSource<out T>(
    val itemCount: Int,
    val itemProvider: (Int) -> T?,
    val itemKey: ((Int) -> Any)? = null,
    val refresh: LoadState = LoadState.NotLoading(true),
    val append: LoadState = LoadState.NotLoading(true),
    val onRetry: () -> Unit = {}
) {
    val hasAppendState: Boolean get() = append !is LoadState.NotLoading
    val isEmpty: Boolean get() = itemCount == 0 && refresh is LoadState.NotLoading && !hasAppendState
}

fun <T : Any> LazyPagingItems<T>.asSource(key: ((T) -> Any)? = null): ContentSource<T> =
    ContentSource(
        itemCount = itemCount,
        itemProvider = { index -> if (index in 0 until itemCount) this[index] else null },
        itemKey = itemKey(key).let { getKey ->
            { index -> if (index in 0 until itemCount) getKey(index) else index }
        },
        refresh = loadState.refresh,
        append = loadState.append,
        onRetry = ::retry
    )

fun <T : Any> List<T>.asSource(key: ((T) -> Any)? = null): ContentSource<T> =
    ContentSource(
        itemCount = size,
        itemProvider = { this[it] },
        itemKey = key?.let { k -> { index -> k(this[index]) } }
    )