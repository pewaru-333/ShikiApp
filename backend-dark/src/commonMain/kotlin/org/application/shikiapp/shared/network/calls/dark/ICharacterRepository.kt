package org.application.shikiapp.shared.network.calls.dark

import com.apollographql.apollo.ApolloClient
import org.application.shikiapp.generated.darkshiki.CharacterQuery
import org.application.shikiapp.shared.models.ui.CharacterT
import org.application.shikiapp.shared.network.calls.repository.CharacterRepository
import org.application.shikiapp.shared.utils.extensions.execute

class ICharacterRepository(private val apollo: ApolloClient) : CharacterRepository {
    override suspend fun getCharacter(id: String): CharacterT {
        (val image = poster, val topic) = apollo.execute(CharacterQuery(listOf(id))).characters.first()

        return object : CharacterT {
            override val topicId = topic?.id
            override val poster = image?.originalUrl
        }
    }
}