package com.osadalakmal.bookend.desktop

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.Button
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.unit.dp
import java.io.File

/**
 * Desktop counterpart of app/.../ui/BookendScreen.kt. Kept as a separate (small) composable
 * rather than shared, since Android and desktop Compose come from different Gradle artifacts
 * (androidx.compose.* vs. the Compose Multiplatform desktop build of the same packages) and
 * sharing it would mean converting the whole project to Kotlin Multiplatform for not much
 * benefit at this size.
 */
@Composable
fun DesktopScreen(vm: DesktopBookendViewModel, pickFile: (title: String) -> File?) {
    val state by vm.state.collectAsState()
    LaunchedEffect(Unit) { vm.scan() }

    MaterialTheme {
        Surface(Modifier.fillMaxSize()) {
            Column(Modifier.padding(20.dp), verticalArrangement = Arrangement.spacedBy(14.dp)) {
                Text("Bookend", style = MaterialTheme.typography.headlineMedium)
                Text(state.status)
                if (state.busy || state.scanning) LinearProgressIndicator(Modifier.fillMaxWidth())

                Text("Kobo", style = MaterialTheme.typography.titleMedium)
                state.devices.forEach { d ->
                    Row(
                        Modifier.fillMaxWidth().clickable { vm.select(d) },
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        RadioButton(selected = state.selected?.host == d.host, onClick = { vm.select(d) })
                        Text("${d.alias} (${d.host})")
                    }
                }
                if (state.devices.isEmpty() && state.selected != null) {
                    Text("Saved: ${state.selected!!.alias} (${state.selected!!.host})")
                }
                OutlinedButton(onClick = vm::scan, enabled = !state.scanning) { Text("Scan for Kobo") }

                Button(
                    onClick = { pickFile("Open ACSM ticket")?.let(vm::handleAcsm) },
                    enabled = !state.busy,
                ) { Text("Open ACSM file…") }
                Button(
                    onClick = { pickFile("Send a book")?.let(vm::handleBook) },
                    enabled = !state.busy,
                ) { Text("Send an EPUB (test)") }

                if (state.needsAdobeSignIn) {
                    var adobeId by remember { mutableStateOf("") }
                    var password by remember { mutableStateOf("") }
                    Text("Adobe ID", style = MaterialTheme.typography.titleMedium)
                    OutlinedTextField(value = adobeId, onValueChange = { adobeId = it }, label = { Text("Email") })
                    OutlinedTextField(
                        value = password,
                        onValueChange = { password = it },
                        label = { Text("Password") },
                        visualTransformation = PasswordVisualTransformation(),
                    )
                    Button(
                        onClick = { vm.signInToAdobe(adobeId, password) },
                        enabled = !state.busy && adobeId.isNotBlank() && password.isNotBlank(),
                    ) { Text("Sign in") }
                }
            }
        }
    }
}
