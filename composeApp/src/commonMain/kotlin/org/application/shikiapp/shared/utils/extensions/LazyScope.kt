package org.application.shikiapp.shared.utils.extensions

import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyListScope
import androidx.compose.foundation.lazy.grid.GridItemSpan
import androidx.compose.foundation.lazy.grid.LazyGridScope
import androidx.compose.foundation.lazy.staggeredgrid.LazyStaggeredGridScope
import androidx.compose.foundation.lazy.staggeredgrid.StaggeredGridItemSpan
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import androidx.paging.LoadState
import org.application.shikiapp.shared.models.ui.list.ContentSource
import org.application.shikiapp.shared.ui.templates.ErrorScreen
import org.application.shikiapp.shared.ui.templates.LoadingScreen

fun LazyListScope.appendLoadState(source: ContentSource<*>) {
    if (source.hasAppendState) {
        item { AppendLoadState(source) }
    }
}

fun LazyGridScope.appendLoadState(source: ContentSource<*>) {
    if (source.hasAppendState) {
        item(
            span = { GridItemSpan(maxLineSpan) },
            content = { AppendLoadState(source) }
        )
    }
}

fun LazyStaggeredGridScope.appendLoadState(source: ContentSource<*>) {
    if (source.hasAppendState) {
        item(
            span = StaggeredGridItemSpan.FullLine,
            content = { AppendLoadState(source) }
        )
    }
}

@Composable
private fun AppendLoadState(source: ContentSource<*>) {
    if (source.append is LoadState.Loading) {
        LoadingScreen(Modifier.padding(8.dp))
    } else {
        ErrorScreen(onRetry = source.onRetry)
    }
}