package org.application.shikiapp.shared.utils.extensions

import kotlin.random.Random

fun <T> List<T>.getRandomTrending(): List<T> {
    val count = 8
    if (size <= count) return this

    val result = ArrayList<T>(count)
    var needed = count
    var left = size

    for (item in this) {
        if (Random.nextInt(left--) < needed) {
            result.add(item)
            if (--needed == 0) break
        }
    }

    return result
}