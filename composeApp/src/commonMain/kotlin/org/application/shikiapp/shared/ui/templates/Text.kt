package org.application.shikiapp.shared.ui.templates

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp

@Composable
fun ParagraphTitle(text: String, modifier: Modifier = Modifier) = Text(
    text = text,
    modifier = modifier,
    fontWeight = FontWeight.W500,
    color = MaterialTheme.colorScheme.onSurface,
    style = MaterialTheme.typography.titleLarge
)

@Composable
fun TextStickyHeader(text: String, modifier: Modifier = Modifier) = Text(
    text = text,
    color = MaterialTheme.colorScheme.onTertiaryContainer,
    style = MaterialTheme.typography.titleMedium,
    modifier = modifier
        .fillMaxWidth()
        .background(MaterialTheme.colorScheme.tertiaryContainer)
        .padding(16.dp, 8.dp)
)