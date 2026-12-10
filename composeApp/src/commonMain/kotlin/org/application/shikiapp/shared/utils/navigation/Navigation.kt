package org.application.shikiapp.shared.utils.navigation

import androidx.compose.foundation.text.TextAutoSize
import androidx.compose.material3.LocalTextStyle
import androidx.compose.material3.Text
import androidx.compose.material3.adaptive.currentWindowAdaptiveInfoV2
import androidx.compose.material3.adaptive.navigationsuite.*
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.ui.unit.sp
import androidx.navigation.NavHostController
import androidx.navigation.compose.NavHost
import androidx.navigation.compose.composable
import androidx.navigation.compose.currentBackStackEntryAsState
import androidx.navigation.navDeepLink
import androidx.navigation.toRoute
import org.application.shikiapp.shared.di.AppConfig
import org.application.shikiapp.shared.di.Preferences
import org.application.shikiapp.shared.network.client.ApiRoutes
import org.application.shikiapp.shared.screens.*
import org.application.shikiapp.shared.ui.templates.VectorIcon
import org.application.shikiapp.shared.utils.enums.Menu
import org.application.shikiapp.shared.utils.extensions.isTopLevelRouteSelected
import org.application.shikiapp.shared.utils.extensions.onNavigationItemClick
import org.application.shikiapp.shared.utils.generateDeepLinks
import org.application.shikiapp.shared.utils.linkedTypeMap
import org.application.shikiapp.shared.utils.navigation.Screen.*
import org.application.shikiapp.shared.utils.ui.AnimeLibLoginScreen
import org.jetbrains.compose.resources.stringResource

@Composable
fun Navigation(navigator: NavHostController) {
    val barVisibility = LocalBarVisibility.current
    val adaptiveInfo = currentWindowAdaptiveInfoV2()

    val navigationBarState = rememberNavigationSuiteScaffoldState()
    val backStack by navigator.currentBackStackEntryAsState()

    val routes = remember { Menu.entries.map(Menu::route) }
    val isTopLevel = remember(backStack) {
        routes.any { backStack.isTopLevelRouteSelected(it) }
    }

    val suiteType = NavigationSuiteScaffoldDefaults.navigationSuiteType(adaptiveInfo)

    LaunchedEffect(isTopLevel, barVisibility.isVisible) {
        if (isTopLevel && barVisibility.isVisible) {
            navigationBarState.show()
        } else {
            navigationBarState.hide()
        }
    }

    fun getLabel(screen: Menu): (@Composable () -> Unit)? {
        val isSelected = backStack.isTopLevelRouteSelected(screen.route)

        if (suiteType == NavigationSuiteType.ShortNavigationBarCompact && !isSelected) {
            return null
        }

        return {
            if (suiteType == NavigationSuiteType.ShortNavigationBarCompact) {
                Text(
                    text = stringResource(screen.title),
                    softWrap = false,
                    autoSize = TextAutoSize.StepBased(
                        minFontSize = 1.sp,
                        maxFontSize = LocalTextStyle.current.fontSize,
                        stepSize = 0.5.sp
                    )
                )
            } else {
                Text(
                    text = stringResource(screen.title),
                    softWrap = false,
                    maxLines = 1
                )
            }
        }
    }

    NavigationSuiteScaffold(
        state = navigationBarState,
        navigationSuiteType = suiteType,
        content = { AppNavHost(navigator) },
        navigationItems = {
            Menu.entries.forEach { screen ->
                NavigationSuiteItem(
                    selected = backStack.isTopLevelRouteSelected(screen.route),
                    onClick = { navigator.onNavigationItemClick(screen.route) },
                    icon = { VectorIcon(screen.icon) },
                    label = getLabel(screen)
                )
            }
        }
    )
}

@Composable
private fun AppNavHost(navigator: NavHostController) =
    NavHost(navigator, Preferences.startPage.value.route) {
        // Bottom menu items //
        composable<Screen.Catalog>(
            typeMap = linkedTypeMap,
            deepLinks = generateDeepLinks<Screen.Catalog>(
                "/animes/studio/{studio}-.*",
                "/animes/studio/{studio}",
                "/mangas/publisher/{publisher}-.*",
                "/mangas/publisher/{publisher}",
                typeMap = linkedTypeMap
            )
        ) {
            CatalogScreen(navigator::navigate)
        }

        composable<Calendar> {
            CalendarScreen(navigator::navigate)
        }

        composable<News> {
            NewsScreen(navigator::navigate)
        }

        composable<Profile>(
            deepLinks = listOf(
                navDeepLink<Login>("*") {
                    uriPattern = "${AppConfig.redirectUri}?code={code}&error={error}&state={state}"
                }
            )
        ) {
            ProfileScreen(navigator::navigate)
        }

        composable<Screen.AnimeLibLogin>(
            deepLinks = listOf(
                navDeepLink<Screen.AnimeLibLogin>("*") {
                    uriPattern = "${ApiRoutes.REDIRECT_URI_LIB}?code={code}&state={state}&error={error}"
                }
            )
        ) {
            val args = it.toRoute<Screen.AnimeLibLogin>()

            AnimeLibLoginScreen(args.code, args.state, args.error) {
                if (!navigator.popBackStack()) {
                    navigator.navigate(Preferences.startPage.value.route)
                }
            }
        }

        // Screens //
        composable<Anime>(deepLinks = generateDeepLinks<Anime>("/animes/{id}-.*", "/animes/{id}")) {
            AnimeScreen(navigator::navigate, navigator::navigateUp)
        }

        composable<Manga>(
            deepLinks = generateDeepLinks<Manga>(
                "/mangas/{id}-.*",
                "/mangas/{id}",
                "/ranobe/{id}-.*",
                "/ranobe/{id}"
            )
        ) {
            MangaScreen(navigator::navigate, navigator::navigateUp)
        }

        composable<Screen.Character>(deepLinks = generateDeepLinks<Screen.Character>("/characters/{id}-.*", "/characters/{id}")) {
            CharacterScreen(navigator::navigate, navigator::navigateUp)
        }

        composable<Person>(deepLinks = generateDeepLinks<Person>("/people/{id}-.*", "/people/{id}")) {
            PersonScreen(navigator::navigate, navigator::navigateUp)
        }

        composable<User>(
            content = { UserScreen(navigator::navigate, navigator::navigateUp) },
            deepLinks = generateDeepLinks<User>(
                "/users/{id}-.*",
                "/users/{id}",
                "/users/{nickname}",
                "/{nickname}"
            )
        )

        composable<Club>(deepLinks = generateDeepLinks<Club>("/clubs/{id}-.*", "/clubs/{id}")) {
            ClubScreen(navigator::navigate, navigator::navigateUp)
        }

        composable<NewsDetail> {
            NewsDetail(navigator::navigate, navigator::navigateUp)
        }

        composable<Screen.UserRates>(linkedTypeMap) {
            UserRates(navigator::navigate, navigator::navigateUp)
        }

        composable<Screen.Watch> {
            WatchScreen(navigator::navigateUp)
        }
    }