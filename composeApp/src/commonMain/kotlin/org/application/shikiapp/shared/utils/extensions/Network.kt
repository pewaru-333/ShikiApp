package org.application.shikiapp.shared.utils.extensions

import com.apollographql.apollo.ApolloClient
import com.apollographql.apollo.api.Query
import kotlinx.coroutines.flow.mapNotNull

suspend fun <D : Query.Data> ApolloClient.execute(query: Query<D>): D =
    query(query).execute().dataAssertNoErrors

fun <D : Query.Data, T : Any> ApolloClient.cachedFlow(query: Query<D>, mapData: (D) -> T?) =
    query(query).toFlow().mapNotNull { mapData(it.dataAssertNoErrors) }