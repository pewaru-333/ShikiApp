package org.application.shikiapp.shared.utils

import androidx.compose.material3.ColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.ProvidedValue
import androidx.compose.runtime.remember
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.text.*
import androidx.compose.ui.window.DialogProperties
import com.fleeksoft.ksoup.Ksoup
import com.fleeksoft.ksoup.nodes.Element
import com.fleeksoft.ksoup.nodes.Node
import com.fleeksoft.ksoup.nodes.TextNode
import org.application.shikiapp.shared.utils.data.DataManagerDesktop
import org.application.shikiapp.shared.utils.data.IDataManager
import org.application.shikiapp.shared.utils.enums.ScreenOrientation
import org.application.shikiapp.shared.utils.permissions.PermissionState
import org.application.shikiapp.shared.utils.ui.HtmlParser
import org.application.shikiapp.shared.utils.ui.IToast
import org.jetbrains.compose.resources.StringResource
import java.text.MessageFormat
import java.util.Locale
import java.util.ResourceBundle
import kotlin.math.absoluteValue


actual fun fromHtml(text: String?): AnnotatedString {
    if (text.isNullOrBlank()) {
        return AnnotatedString(BLANK)
    }

    val body = Ksoup.parse(text).body()
    HtmlParser.localizeNameSpans(body)

    return buildAnnotatedString {
        var blockBreak = false
        var endBreak = true

        fun appendText(value: String, preserveWhitespace: Boolean) {
            val content = if (blockBreak && !preserveWhitespace) value.trimStart(' ') else value
            if (content.isEmpty()) return

            if (blockBreak && !endBreak && !content.startsWith('\n')) {
                append('\n')
            }

            blockBreak = false
            append(content)
            endBreak = content.endsWith('\n')
        }

        fun appendNode(node: Node, preformatted: Boolean) {
            when (node) {
                is TextNode -> appendText(
                    value = if (preformatted) node.getWholeText() else node.text(),
                    preserveWhitespace = preformatted
                )

                is Element -> {
                    val tag = node.normalName()
                    val isBlock = tag == "p" || tag == "div" || tag == "li" || tag == "pre"
                    val whitespace = preformatted || tag == "pre"

                    fun appendChildren() {
                        node.childNodes().forEach { appendNode(it, whitespace) }
                    }

                    if (isBlock) {
                        blockBreak = true
                    }

                    when (tag) {
                        "a" -> {
                            val href = node.attr("href").trim()
                            if (href.isEmpty()) {
                                appendChildren()
                            } else {
                                val url = node.absUrl("href").ifEmpty { href }
                                val styles = TextLinkStyles(HtmlParser.getStyleForTag(tag))
                                withLink(LinkAnnotation.Url(url, styles)) { appendChildren() }
                            }
                        }

                        "li" -> {
                            appendText(value = "  • ", preserveWhitespace = true)
                            appendChildren()
                        }

                        "br" -> appendText(value = "\n", preserveWhitespace = true)
                        "p", "div" -> appendChildren()
                        else -> withStyle(HtmlParser.getStyleForTag(tag)) { appendChildren() }
                    }

                    if (isBlock) {
                        blockBreak = true
                    }
                }
            }
        }

        body.childNodes().forEach { appendNode(it, preformatted = false) }
    }
}

fun getDefaultLocale(): String = Locale.getDefault().language

actual fun isDynamicColorAvailable() = false

actual object AppLocale {
    private val defaultLocale = getDefaultLocale()

    private val AppLocale = staticCompositionLocalOf { defaultLocale }

    actual val current: String
        @Composable get() = getDefaultLocale()

    @Composable
    actual infix fun provides(value: String?): ProvidedValue<*> {
        val locale = Locale.forLanguageTag(value ?: current)
        Locale.setDefault(locale)

        return AppLocale provides locale.language
    }
}

@Composable
actual fun rememberDataManager(): Pair<IDataManager, PermissionState> = remember {
    val permissionState = object : PermissionState {
        override var isGranted: Boolean
            get() = true
            set(_) = Unit

        override var showRationale: Boolean
            get() = false
            set(_) = Unit

        override fun launchRequest() = Unit
        override fun refresh() = Unit
        override fun openSettings() = Unit
    }

    DataManagerDesktop() to permissionState
}

private object DesktopToast : IToast {
    override fun onShow(resource: StringResource) = Unit
    override fun onShow(text: String) = Unit
}

@Composable
actual fun rememberToastState(): IToast = DesktopToast

@Composable
actual fun platformColorScheme(darkTheme: Boolean, dynamicColor: Boolean): ColorScheme? = null

@Composable
actual fun EdgeToEdge(darkTheme: Boolean, isAmoled: Boolean) = Unit

@Composable
actual fun LockScreenOrientation(orientation: ScreenOrientation) = Unit

@Composable
actual fun HideSystemBars() = Unit

@Composable
actual fun DialogSystemBarColors() = Unit

actual fun formatRelativeDays(daysAgo: Int): String {
    val locale = Locale.getDefault()
    val strings = ResourceBundle.getBundle("relative_days", locale)

    return when (daysAgo) {
        0 -> strings.getString("today")
        1 -> strings.getString("yesterday")
        else -> {
            val count = daysAgo.toLong().absoluteValue
            val form = when {
                strings.locale.language == "en" -> count
                count % 100 in 11L..14L -> 0L
                else -> count % 10
            }

            MessageFormat(strings.getString("daysAgo"), locale).format(arrayOf<Number>(daysAgo, form))
        }
    }
}

actual fun getFullscreenDialogProperties() = DialogProperties(usePlatformDefaultWidth = false)