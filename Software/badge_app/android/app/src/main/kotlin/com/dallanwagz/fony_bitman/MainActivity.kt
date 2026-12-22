package com.dallanwagz.fony_bitman

import android.Manifest
import android.bluetooth.BluetoothAdapter
import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Build
import android.os.SystemClock
import android.provider.Settings
import io.flutter.embedding.android.FlutterActivity
import io.flutter.embedding.engine.FlutterEngine
import io.flutter.plugin.common.MethodChannel

/**
 * Answers lib/app/phone_access.dart: the Bluetooth permission, which flutter_reactive_ble does not ask for, and the
 * system pages that solve a Bluetooth problem or connect the sound (SPEC-APP SR5, SR7, AC4). What the answers mean is decided in Dart.
 */
class MainActivity : FlutterActivity() {
    private var asking: MethodChannel.Result? = null
    private var askedAt = 0L

    /** Android 12 split Bluetooth from location. */
    private val legacy = Build.VERSION.SDK_INT < Build.VERSION_CODES.S

    private val permissions =
        if (legacy) {
            arrayOf(Manifest.permission.ACCESS_FINE_LOCATION)
        } else {
            arrayOf(Manifest.permission.BLUETOOTH_SCAN, Manifest.permission.BLUETOOTH_CONNECT)
        }

    override fun configureFlutterEngine(flutterEngine: FlutterEngine) {
        super.configureFlutterEngine(flutterEngine)
        MethodChannel(flutterEngine.dartExecutor.binaryMessenger, "fony_bitman/phone").setMethodCallHandler { call, result ->
            when (call.method) {
                "permission" -> result.success(report())
                "request" -> request(result)
                "openAppSettings" -> {
                    open(Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS, Uri.fromParts("package", packageName, null)))
                    result.success(null)
                }
                "turnOnBluetooth" -> {
                    if (!open(Intent(BluetoothAdapter.ACTION_REQUEST_ENABLE))) open(Intent(Settings.ACTION_BLUETOOTH_SETTINGS))
                    result.success(null)
                }
                "openLocationSettings" -> {
                    open(Intent(Settings.ACTION_LOCATION_SOURCE_SETTINGS))
                    result.success(null)
                }
                "openBluetoothSettings" -> {
                    if (!open(Intent(Settings.ACTION_BLUETOOTH_SETTINGS))) open(Intent(Settings.ACTION_SETTINGS))
                    result.success(null)
                }
                else -> result.notImplemented()
            }
        }
    }

    override fun cleanUpFlutterEngine(flutterEngine: FlutterEngine) {
        answer()
        super.cleanUpFlutterEngine(flutterEngine)
    }

    private fun report(): Map<String, Any> = mapOf(
        "granted" to permissions.all { checkSelfPermission(it) == PackageManager.PERMISSION_GRANTED },
        "explain" to permissions.any { shouldShowRequestPermissionRationale(it) },
        "legacy" to legacy,
        "elapsedMs" to if (askedAt == 0L) 0L else SystemClock.elapsedRealtime() - askedAt,
    )

    private fun request(result: MethodChannel.Result) {
        if (asking != null) {
            result.error("busy", "The question is already open", null)
            return
        }
        asking = result
        askedAt = SystemClock.elapsedRealtime()
        requestPermissions(permissions, REQUEST_CODE)
    }

    override fun onRequestPermissionsResult(requestCode: Int, permissions: Array<out String>, grantResults: IntArray) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        if (requestCode == REQUEST_CODE) answer()
    }

    /** Reports what is granted now, however the question ended. */
    private fun answer() {
        asking?.success(report())
        asking = null
        askedAt = 0L
    }

    private fun open(intent: Intent): Boolean = try {
        startActivity(intent)
        true
    } catch (_: RuntimeException) { // no such page on this phone, or not allowed to open it
        false
    }

    private companion object {
        const val REQUEST_CODE = 0xB1E
    }
}
