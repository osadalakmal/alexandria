package com.osadalakmal.bookend

import android.content.Intent
import android.net.Uri
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.compose.setContent
import androidx.activity.result.contract.ActivityResultContracts
import androidx.activity.viewModels
import com.osadalakmal.bookend.ui.BookendScreen

class MainActivity : ComponentActivity() {
    private val vm: BookendViewModel by viewModels()

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContent {
            val picker = rememberLauncherForActivityResult(ActivityResultContracts.GetContent()) { uri ->
                uri?.let(vm::handleBook)
            }
            BookendScreen(vm, onPickBook = { picker.launch("*/*") })
        }
        if (savedInstanceState == null) handle(intent)
        vm.scan()
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        handle(intent)
    }

    private fun handle(intent: Intent) {
        val uri: Uri? = when (intent.action) {
            Intent.ACTION_VIEW -> intent.data
            Intent.ACTION_SEND -> @Suppress("DEPRECATION") intent.getParcelableExtra(Intent.EXTRA_STREAM)
            else -> null
        }
        uri?.let(vm::handleAcsm)
    }
}
