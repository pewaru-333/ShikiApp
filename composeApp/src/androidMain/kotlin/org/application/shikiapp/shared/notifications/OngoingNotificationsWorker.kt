package org.application.shikiapp.shared.notifications

import android.content.Context
import androidx.work.Constraints
import androidx.work.CoroutineWorker
import androidx.work.ExistingPeriodicWorkPolicy
import androidx.work.NetworkType
import androidx.work.PeriodicWorkRequest
import androidx.work.WorkManager
import androidx.work.WorkerParameters
import kotlinx.coroutines.CancellationException
import org.application.shikiapp.shared.di.Preferences
import java.util.concurrent.TimeUnit

class OngoingNotificationsWorker(
    appContext: Context,
    workerParameters: WorkerParameters
) : CoroutineWorker(appContext, workerParameters) {
    override suspend fun doWork(): Result {
        if (!Preferences.notifyOngoing.value || Preferences.token == null) return Result.success()

        return try {
            OngoingNotificationsChecker(
                onEvents = { AndroidOngoingNotifications(applicationContext).show(it) }
            ).check(force = true)

            Result.success()
        } catch (e: CancellationException) {
            throw e
        } catch (_: Exception) {
            Result.retry()
        }
    }

    companion object {
        private const val WORK_NAME = "ongoing_notifications"
        private const val FLEX_HOURS = 1L

        fun enqueue(context: Context) {
            val interval = Preferences.notificationsInterval.value.hours.toLong()

            val builder = if (interval > FLEX_HOURS) {
                PeriodicWorkRequest.Builder(
                    OngoingNotificationsWorker::class.java,
                    interval,
                    TimeUnit.HOURS,
                    FLEX_HOURS,
                    TimeUnit.HOURS
                )
            } else {
                PeriodicWorkRequest.Builder(
                    OngoingNotificationsWorker::class.java,
                    interval,
                    TimeUnit.HOURS
                )
            }

            val request = builder
                .setConstraints(Constraints.Builder().setRequiredNetworkType(NetworkType.CONNECTED).build())
                .build()

            WorkManager.getInstance(context).enqueueUniquePeriodicWork(
                WORK_NAME,
                ExistingPeriodicWorkPolicy.UPDATE,
                request
            )
        }

        fun cancel(context: Context) {
            WorkManager.getInstance(context).cancelUniqueWork(WORK_NAME)
        }
    }
}
