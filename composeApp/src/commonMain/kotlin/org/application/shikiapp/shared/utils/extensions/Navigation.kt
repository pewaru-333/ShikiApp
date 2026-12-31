package org.application.shikiapp.shared.utils.extensions

import androidx.navigation.NavBackStackEntry
import androidx.navigation.NavDestination.Companion.hasRoute
import androidx.navigation.NavGraph.Companion.findStartDestination
import androidx.navigation.NavHostController
import androidx.navigation.toRoute
import org.application.shikiapp.shared.utils.navigation.Screen

fun NavHostController.onNavigationItemClick(route: Screen) {
    val backStack = currentBackStack.value
    val index = backStack.indexOfLast { it.destination.hasRoute(route::class) }

    if (index != -1) {
        if (index == backStack.lastIndex) {
            return
        }

        navigate(route) {
            popUpTo(route::class) { inclusive = false }
            launchSingleTop = true
        }
    } else {
        navigate(route) {
            popUpTo(graph.findStartDestination().id) {
                saveState = true
            }

            launchSingleTop = true
            restoreState = true
        }
    }
}

fun NavBackStackEntry?.isTopLevelRouteSelected(route: Screen): Boolean {
    if (this == null || !destination.hasRoute(route::class)) return false
    if (route !is Screen.UserRates) return true

    return try {
        toRoute<Screen.UserRates>().editable == route.editable
    } catch (_: Exception) {
        false
    }
}