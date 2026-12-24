package org.application.shikiapp.shared.utils.enums

import org.jetbrains.compose.resources.StringResource
import shikiapp.composeapp.generated.resources.Res
import shikiapp.composeapp.generated.resources.preference_ongoing_notifications_interval_1
import shikiapp.composeapp.generated.resources.preference_ongoing_notifications_interval_12
import shikiapp.composeapp.generated.resources.preference_ongoing_notifications_interval_24
import shikiapp.composeapp.generated.resources.preference_ongoing_notifications_interval_3
import shikiapp.composeapp.generated.resources.preference_ongoing_notifications_interval_6
import kotlin.time.Duration
import kotlin.time.Duration.Companion.hours

enum class NotificationInterval(val hours: Int, val title: StringResource) {
    HOUR_1(1, Res.string.preference_ongoing_notifications_interval_1),
    HOURS_3(3, Res.string.preference_ongoing_notifications_interval_3),
    HOURS_6(6, Res.string.preference_ongoing_notifications_interval_6),
    HOURS_12(12, Res.string.preference_ongoing_notifications_interval_12),
    HOURS_24(24, Res.string.preference_ongoing_notifications_interval_24);

    val duration: Duration get() = hours.hours
}
