package com.osadalakmal.bookend

import com.osadalakmal.bookend.acsm.AcsmException
import com.osadalakmal.bookend.acsm.UnavailableFulfiller
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

class AcsmFulfillerTest {
    @Test
    fun placeholderFulfillerReportsUnavailable() {
        val result = runCatching {
            runBlocking { UnavailableFulfiller().fulfil(File("x.acsm"), File(".")) }
        }
        assertTrue(result.exceptionOrNull() is AcsmException.Unavailable)
    }
}
