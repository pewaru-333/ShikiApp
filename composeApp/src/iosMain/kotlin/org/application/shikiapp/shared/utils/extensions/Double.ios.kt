package org.application.shikiapp.shared.utils.extensions

import platform.Foundation.NSNumber
import platform.Foundation.NSNumberFormatter
import platform.Foundation.NSNumberFormatterDecimalStyle

actual fun Double.format(fractionDigits: Int): String {
    val digits = fractionDigits.coerceAtLeast(0).toULong()
    val formatter = NSNumberFormatter()
    formatter.numberStyle = NSNumberFormatterDecimalStyle
    formatter.minimumFractionDigits = digits
    formatter.maximumFractionDigits = digits

    return formatter.stringFromNumber(NSNumber(this)) ?: toString()
}