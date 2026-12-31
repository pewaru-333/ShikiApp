package org.application.shikiapp.shared.models.viewModels

import androidx.lifecycle.SavedStateHandle
import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import androidx.navigation.toRoute
import io.ktor.client.plugins.ClientRequestException
import io.ktor.http.isSuccess
import kotlinx.coroutines.*
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.flow.*
import kotlinx.serialization.builtins.nullable
import org.application.shikiapp.shared.di.Preferences
import org.application.shikiapp.shared.events.RateEvent
import org.application.shikiapp.shared.models.data.NewRate
import org.application.shikiapp.shared.models.data.UserRateItem
import org.application.shikiapp.shared.models.states.NewRateState
import org.application.shikiapp.shared.models.states.UserRateUiEvent
import org.application.shikiapp.shared.models.states.UserRatesState
import org.application.shikiapp.shared.models.ui.UserRate
import org.application.shikiapp.shared.models.ui.mappers.mapper
import org.application.shikiapp.shared.network.client.Network
import org.application.shikiapp.shared.network.response.RatesResponse
import org.application.shikiapp.shared.utils.BLANK
import org.application.shikiapp.shared.utils.enums.*
import org.application.shikiapp.shared.utils.extensions.isDigitsOnly
import org.application.shikiapp.shared.utils.extensions.safeValueOf
import org.application.shikiapp.shared.utils.extensions.toDefaultValue
import org.application.shikiapp.shared.utils.navigation.Screen
import org.application.shikiapp.shared.utils.serializableNavType
import kotlin.reflect.typeOf

class UserRateViewModel(saved: SavedStateHandle) : ViewModel() {
    private val args = runCatching {
        saved.toRoute<Screen.UserRates>(
            typeMap = mapOf(typeOf<LinkedType?>() to serializableNavType(LinkedType.serializer().nullable))
        )
    }.getOrNull()

    private val _type = MutableStateFlow(args?.type ?: Preferences.userRatesStartType.value)
    val type = _type.stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000L), _type.value)

    val editable = args?.editable ?: false
    val userId = if (editable) Preferences.userId.value else args?.id?.toLongOrNull()

    private val _response = MutableStateFlow<RatesResponse>(RatesResponse.Loading)
    val response = _response
        .onStart { loadRates() }
        .stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000L), RatesResponse.Loading)

    private val _ratesState = MutableStateFlow(UserRatesState())
    val ratesState = _ratesState.stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000L), UserRatesState())

    val newRate: StateFlow<NewRateState>
        field = MutableStateFlow(NewRateState())

    private val _rateUiEvent = Channel<UserRateUiEvent>()
    val rateUiEvent = _rateUiEvent.receiveAsFlow()

    val rates = combine(
        flow = _response,
        flow2 = _ratesState.distinctUntilChanged { old, new ->
            old.search == new.search && old.order == new.order && old.direction == new.direction
        }
    ) { response, state ->
        if (response !is RatesResponse.Success) return@combine state to emptyMap()

        val typeComparator = when (state.order) {
            OrderRates.TITLE -> compareBy(UserRate::title)
            OrderRates.SCORE -> compareBy(UserRate::score)
            OrderRates.EPISODES -> compareBy(UserRate::episodesSorting)
            OrderRates.KIND -> compareBy { it.kindEnum.ordinal }
            OrderRates.CREATED_AT -> compareBy(UserRate::createdAt)
            OrderRates.UPDATED_AT -> compareBy(UserRate::updatedAt)
        }

        val orderComparator = when (state.direction) {
            OrderDirection.ASCENDING -> typeComparator.thenBy(UserRate::title)
            OrderDirection.DESCENDING -> typeComparator.thenBy(UserRate::title).reversed()
        }

        val filtered = if (state.search.isBlank()) response.rates
        else response.rates.filter { it.title.contains(state.search, ignoreCase = true) }

        val sortedRates = filtered
            .groupBy { Enum.safeValueOf<WatchStatus>(it.status) }
            .mapValues { [_, value] -> value.sortedWith(orderComparator) }

        state to sortedRates
    }
        .flowOn(Dispatchers.Default)
        .stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000L), _ratesState.value to emptyMap())

    fun loadRates(type: LinkedType = _type.value) {
        if (userId == null) return

        viewModelScope.launch {
            try {
                if (Preferences.token == null && editable) {
                    _response.emit(RatesResponse.Unlogged)
                    return@launch
                }

                if (_response.value !is RatesResponse.Success) {
                    _response.emit(RatesResponse.Loading)
                }

                val rates = withContext(Dispatchers.Default) {
                    val allRates = ArrayList<UserRate>()
                    val limit = 5000
                    var page = 1

                    do {
                        val response = if (type == LinkedType.ANIME) {
                            Network.rates.getAnimeRates(userId, page, limit)
                        } else {
                            Network.rates.getMangaRates(userId, page, limit)
                        }.orEmpty()

                        response.mapTo(allRates, UserRateItem::mapper)
                        page++
                    } while (response.size >= limit)

                    allRates.distinctBy(UserRate::id)
                }
                _response.emit(RatesResponse.Success(rates))
            } catch (e: CancellationException) {
                throw e
            } catch (e: ClientRequestException) {
                _response.emit(
                    value = if (e.response.status.value == 403) RatesResponse.NoAccess
                    else RatesResponse.Error
                )
            } catch (_: Exception) {
                _response.emit(RatesResponse.Error)
            } finally {
                if (isActive) {
                    _ratesState.update { it.copy(isRefreshing = false) }
                }
            }
        }
    }

    fun onSortChanged(orderType: OrderRates) {
        _ratesState.update {
            if (orderType == it.order) {
                it.copy(
                    direction = if (it.direction == OrderDirection.ASCENDING) OrderDirection.DESCENDING
                    else OrderDirection.ASCENDING
                )
            } else {
                it.copy(
                    order = orderType,
                    direction = OrderDirection.ASCENDING
                )
            }
        }

        if (Preferences.rememberRatesOrder.value) {
            Preferences.lastListOrder.value = _ratesState.value.order
            Preferences.lastListOrderDirection.value = _ratesState.value.direction
        }
    }

    fun toggleDialog() = _ratesState.update { it.copy(showDialog = !it.showDialog) }
    fun setSearch(text: String) = _ratesState.update { it.copy(search = text) }

    fun setLinkedType(type: LinkedType) {
        if (_type.value == type) return

        _type.value = type
        _ratesState.update { it.copy(search = BLANK, isRefreshing = false) }
        _response.value = RatesResponse.Loading

        loadRates(type)
    }

    fun reload(type: LinkedType = _type.value) {
        if (userId == null) return

        _ratesState.update { it.copy(isRefreshing = true) }
        _response.value = RatesResponse.Loading
        loadRates(type)
    }

    fun getRate(rate: UserRate, linkedType: LinkedType = type.value) {
        val status = Enum.safeValueOf<WatchStatus>(rate.status)

        newRate.update { state ->
            state.copy(
                id = rate.id.toString(),
                status = status.name,
                statusName = linkedType.getWatchStatusTitle(status),
                score = Score.entries[rate.score],
                chapters = rate.chapters.takeIf { it > 0 }?.toString(),
                episodes = rate.episodes.takeIf { it > 0 }?.toString(),
                volumes = rate.volumes.takeIf { it > 0 }?.toString(),
                rewatches = rate.rewatches.takeIf { it > 0 }?.toString(),
                text = rate.text.orEmpty()
            )
        }

        _ratesState.update { it.copy(showDialog = true) }
    }

    private fun changeRate(
        onStart: () -> Unit,
        onReload: () -> Unit,
        onError: () -> Unit,
        request: suspend () -> Unit
    ) {
        viewModelScope.launch {
            onStart()
            try {
                request()
            } catch (e: CancellationException) {
                throw e
            } catch (_: Exception) {
                ensureActive()
                onError()
                return@launch
            }
            onReload()
        }
    }

    fun create(
        id: String,
        targetType: LinkedType,
        onCreate: () -> Unit,
        onReload: () -> Unit,
        onError: () -> Unit
    ) = changeRate(onCreate, onReload, onError) {
        Network.rates.createRate(
            newRate.value.toRequest().copy(
                userId = Preferences.userId.value,
                targetId = id.toLong(),
                targetType = if (targetType == LinkedType.ANIME) "Anime" else "Manga"
            )
        )
    }

    fun update(rateId: String, onUpdate: () -> Unit, onReload: () -> Unit, onError: () -> Unit) =
        changeRate(onUpdate, onReload, onError) {
            Network.rates.updateRate(rateId.toLong(), newRate.value.toRequest())
        }

    fun delete(rateId: String, onDelete: () -> Unit, onReload: () -> Unit, onError: () -> Unit) =
        changeRate(onDelete, onReload, onError) {
            Network.rates.delete(rateId.toLong())
            newRate.emit(NewRateState())
        }

    fun update(rateId: String) {
        viewModelScope.launch {
            val id = rateId.toLongOrNull() ?: return@launch _rateUiEvent.send(UserRateUiEvent.Error)
            if (_response.value !is RatesResponse.Success) return@launch

            _rateUiEvent.send(UserRateUiEvent.UpdateStart(id))
            _ratesState.update { it.copy(showDialog = false) }

            try {
                val rate = Network.rates.updateRate(id, newRate.value.toRequest(clearEmpty = true))

                _response.update applyRate@{ current ->
                    if (current !is RatesResponse.Success) return@applyRate current
                    val index = current.rates.indexOfFirst { it.id == rate.id }
                    if (index < 0) return@applyRate current

                    val updated = current.rates[index].copy(
                        status = rate.status,
                        score = rate.score,
                        chapters = rate.chapters ?: 0,
                        episodes = rate.episodes ?: 0,
                        volumes = rate.volumes ?: 0,
                        rewatches = rate.rewatches ?: 0,
                        text = rate.text
                    )

                    RatesResponse.Success(current.rates.toMutableList().apply { this[index] = updated })
                }
            } catch (e: CancellationException) {
                throw e
            } catch (_: Exception) {
                _rateUiEvent.send(UserRateUiEvent.Error)
            } finally {
                _rateUiEvent.send(UserRateUiEvent.UpdateFinish)
            }
        }
    }

    fun delete(rateId: String) {
        viewModelScope.launch {
            val id = rateId.toLongOrNull() ?: return@launch _rateUiEvent.send(UserRateUiEvent.Error)
            _rateUiEvent.send(UserRateUiEvent.DeleteStart(id))
            _ratesState.update { it.copy(showDialog = false) }

            try {
                Network.rates.delete(id)
                _response.update { current ->
                    if (current is RatesResponse.Success) RatesResponse.Success(current.rates.filterNot { it.id == id })
                    else current
                }
            } catch (e: CancellationException) {
                throw e
            } catch (_: Exception) {
                _rateUiEvent.send(UserRateUiEvent.Error)
            } finally {
                _rateUiEvent.send(UserRateUiEvent.DeleteFinish)
            }
        }
    }

    fun increment(rateId: Long) {
        viewModelScope.launch {
            _rateUiEvent.send(UserRateUiEvent.IncrementStart(rateId))

            try {
                val request = Network.rates.increment(rateId)

                if (!request.status.isSuccess()) {
                    _rateUiEvent.send(UserRateUiEvent.Error)
                    return@launch
                }

                with(_response.value) {
                    if (this !is RatesResponse.Success) return@launch

                    val newRates = rates.map { rate ->
                        if (rate.id == rateId) {
                            if (_type.value == LinkedType.ANIME) {
                                rate.copy(episodes = rate.episodes + 1)
                            } else
                                rate.copy(chapters = rate.chapters + 1)
                        } else {
                            rate
                        }
                    }

                    _response.emit(RatesResponse.Success(newRates))
                }
            } catch (e: CancellationException) {
                throw e
            } catch (_: Exception) {
                _rateUiEvent.send(UserRateUiEvent.Error)
            } finally {
                _rateUiEvent.send(UserRateUiEvent.IncrementFinish)
            }
        }
    }

    fun onEvent(event: RateEvent) = when (event) {
        is RateEvent.SetRateId -> newRate.update { it.copy(id = event.rateId) }

        is RateEvent.SetStatus -> newRate.update {
            it.copy(
                status = event.status.name,
                statusName = event.type.getWatchStatusTitle(event.status)
            )
        }

        is RateEvent.SetScore -> newRate.update { it.copy(score = event.score) }

        is RateEvent.SetChapters -> with(event.chapters) {
            val value = this?.ifEmpty { null }

            if (value == null || value.isDigitsOnly()) {
                newRate.update {
                    it.copy(chapters = value)
                }
            }
        }

        is RateEvent.SetEpisodes -> with(event.episodes) {
            val value = this?.ifEmpty { null }

            if (value == null || value.isDigitsOnly()) {
                newRate.update {
                    it.copy(episodes = value)
                }
            }
        }

        is RateEvent.SetVolumes -> with(event.volumes) {
            val value = this?.ifEmpty { null }

            if (value == null || value.isDigitsOnly()) {
                newRate.update {
                    it.copy(volumes = value)
                }
            }
        }

        is RateEvent.SetRewatches -> with(event.rewatches) {
            val value = this?.ifEmpty { null }

            if (value == null || value.isDigitsOnly()) {
                newRate.update {
                    it.copy(rewatches = value)
                }
            }
        }

        is RateEvent.SetText -> newRate.update { it.copy(text = event.text.orEmpty()) }
    }

    private fun NewRateState.toRequest(clearEmpty: Boolean = false) = NewRate(
        status = status?.lowercase(),
        score = score?.score?.toString(),
        chapters = if (clearEmpty) chapters.toDefaultValue() else chapters,
        episodes = if (clearEmpty) episodes.toDefaultValue() else episodes,
        volumes = if (clearEmpty) volumes.toDefaultValue() else volumes,
        rewatches = if (clearEmpty) rewatches.toDefaultValue() else rewatches,
        text = text
    )
}