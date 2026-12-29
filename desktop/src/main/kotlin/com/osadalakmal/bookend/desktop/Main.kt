package com.osadalakmal.bookend.desktop

import androidx.compose.runtime.remember
import androidx.compose.ui.window.Window
import androidx.compose.ui.window.application
import java.awt.FileDialog
import java.awt.Frame
import java.io.File

fun main() = application {
    val vm = remember { DesktopBookendViewModel() }
    Window(onCloseRequest = { vm.close(); exitApplication() }, title = "Bookend") {
        DesktopScreen(vm, pickFile = { title -> pickFile(window, title) })
    }
}

private fun pickFile(parent: Frame, title: String): File? {
    val dialog = FileDialog(parent, title, FileDialog.LOAD)
    dialog.isVisible = true
    val name = dialog.file ?: return null
    return File(dialog.directory, name)
}
