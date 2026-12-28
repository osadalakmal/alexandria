package com.osadalakmal.bookend.ui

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
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.unit.dp
import com.osadalakmal.bookend.BookendViewModel

@Composable
fun BookendScreen(vm: BookendViewModel, onPickBook: () -> Unit) {
    val state by vm.state.collectAsState()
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
                Button(onClick = onPickBook, enabled = !state.busy) { Text("Send an EPUB (test)") }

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
