package app.pigeon.ui.sheets

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.Text
import androidx.compose.material3.rememberModalBottomSheetState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import app.pigeon.ui.components.PigeonOutlinedField
import app.pigeon.ui.components.PigeonPrimaryButton
import app.pigeon.ui.components.PigeonSecondaryButton
import app.pigeon.ui.theme.PigeonPalette

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun AddByIpSheet(
    onAdd: (ip: String, port: Int, name: String) -> String,
    onDismiss: () -> Unit,
) {
    val palette = PigeonPalette.current
    val sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true)
    var ip by remember { mutableStateOf("") }
    var port by remember { mutableStateOf("47821") }
    var name by remember { mutableStateOf("") }
    var err by remember { mutableStateOf("") }

    ModalBottomSheet(
        onDismissRequest = onDismiss,
        sheetState = sheetState,
        containerColor = palette.bgSurface,
        contentColor = palette.textPrimary,
    ) {
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .navigationBarsPadding()
                .padding(horizontal = 20.dp)
                .padding(bottom = 20.dp),
        ) {
            Text(
                text = "Add Device",
                style = MaterialTheme.typography.titleMedium,
                color = palette.textPrimary,
            )
            Spacer(Modifier.height(14.dp))

            PigeonOutlinedField(
                value = ip,
                onValueChange = {
                    ip = it
                    err = ""
                },
                label = "IP address",
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Uri),
                modifier = Modifier.fillMaxWidth(),
            )
            Spacer(Modifier.height(10.dp))
            PigeonOutlinedField(
                value = port,
                onValueChange = {
                    port = it
                    err = ""
                },
                label = "Port",
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
                modifier = Modifier.fillMaxWidth(),
            )
            Spacer(Modifier.height(10.dp))
            PigeonOutlinedField(
                value = name,
                onValueChange = { name = it },
                label = "Name",
                modifier = Modifier.fillMaxWidth(),
            )

            if (err.isNotEmpty()) {
                Spacer(Modifier.height(8.dp))
                Text(
                    text = err,
                    style = MaterialTheme.typography.bodySmall,
                    color = palette.statusError,
                )
            }

            Spacer(Modifier.height(20.dp))

            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(12.dp),
            ) {
                PigeonSecondaryButton(
                    text = "Cancel",
                    onClick = onDismiss,
                    modifier = Modifier.weight(1f),
                )
                PigeonPrimaryButton(
                    text = "Add",
                    onClick = {
                        val p = port.toIntOrNull() ?: 0
                        val res = onAdd(ip.trim(), p, name.trim())
                        if (res.isEmpty()) onDismiss() else err = res
                    },
                    modifier = Modifier.weight(1f),
                )
            }
        }
    }
}
