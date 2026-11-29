package org.application.shikiapp.shared.utils.extensions

import kotlinx.datetime.*
import org.application.shikiapp.shared.utils.AppLocale
import org.application.shikiapp.shared.utils.enums.DateStyle
import platform.Foundation.*

actual fun LocalDate.format(pattern: String) = atTime(0, 0).formatDate(this::toString) { dateFormat = pattern }

actual fun LocalDate.format(style: DateStyle) = atTime(0, 0).formatDate(this::toString) {
    dateStyle = when (style) {
        DateStyle.SHORT -> NSDateFormatterShortStyle
        DateStyle.MEDIUM -> NSDateFormatterMediumStyle
        DateStyle.LONG -> NSDateFormatterLongStyle
        DateStyle.FULL -> NSDateFormatterFullStyle
    }
}

actual fun LocalDateTime.format(pattern: String) = formatDate(this::toString) { dateFormat = pattern }

private inline fun LocalDateTime.formatDate(fallback: () -> String, configure: NSDateFormatter.() -> Unit): String {
    val date = try {
        toInstant(TimeZone.UTC).toNSDate()
    } catch (_: IllegalArgumentException) {
        return fallback()
    }

    val formatter = NSDateFormatter()
    formatter.locale = NSLocale(AppLocale.getLocale())
    formatter.calendar = NSCalendar(calendarIdentifier = NSCalendarIdentifierGregorian)
    formatter.timeZone = NSTimeZone.timeZoneForSecondsFromGMT(0)
    formatter.configure()

    return formatter.stringFromDate(date)
}