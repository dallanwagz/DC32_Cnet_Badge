package com.dallanwagz.fony_bitman

import android.annotation.SuppressLint
import android.app.Activity
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothManager
import android.bluetooth.BluetoothStatusCodes
import android.companion.AssociationInfo
import android.companion.AssociationRequest
import android.companion.BluetoothDeviceFilter
import android.companion.CompanionDeviceManager
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.IntentSender
import android.content.pm.PackageManager
import android.os.Build
import android.os.Handler
import android.os.Looper
import androidx.annotation.RequiresApi

/**
 * Connects the badge's sound without the system's settings, where Android lets an app do that (SPEC-PAIR K19).
 *
 * API 37 has a public way: `connect()`, for a device the person associated with the app, after `createBond()` for the
 * Classic side. Before that an app can only start a bond, and Android refuses it for a badge that is already bonded over
 * LE. The badge's address is the same for both sides.
 *
 * Only called after a tap, and with BLUETOOTH_CONNECT granted: the app is connected to the badge by then.
 */
@SuppressLint("MissingPermission")
class SoundConnector(private val activity: Activity) {
    private val main = Handler(Looper.getMainLooper())
    private var done: ((Boolean) -> Unit)? = null
    private var bondWatcher: BroadcastReceiver? = null

    /** Goes up with every try and its end; a late callback finds another number. */
    private var run = 0

    fun canConnect(address: String): Boolean = attempt {
        if (Build.VERSION.SDK_INT >= 37) {
            activity.packageManager.hasSystemFeature(PackageManager.FEATURE_COMPANION_DEVICE_SETUP)
        } else {
            device(address).bondState == BluetoothDevice.BOND_NONE
        }
    }

    /** [answer] is called once: true when Android has started to connect. Whether it worked, only the badge can tell. */
    fun connect(address: String, hasKey: Boolean, answer: (Boolean) -> Unit) {
        end()
        done = answer
        val mine = run
        val started = attempt {
            if (Build.VERSION.SDK_INT >= 37) {
                associate(address, mine) { bondAndConnect(address, hasKey, mine) }
                true
            } else {
                device(address).createBond().also { if (it) finish(true) }
            }
        }
        if (!started && mine == run) finish(false)
    }

    fun end() {
        finish(false)
        run++
    }

    /** The system's "allow this app to use the badge" page was closed. A yes also calls onAssociationCreated. */
    fun answered(resultCode: Int) {
        if (resultCode != Activity.RESULT_OK) finish(false)
    }

    private fun finish(ok: Boolean) {
        main.removeCallbacksAndMessages(null)
        bondWatcher?.let { attempt { activity.unregisterReceiver(it); true } }
        bondWatcher = null
        val answer = done
        done = null
        answer?.invoke(ok)
    }

    private fun device(address: String): BluetoothDevice =
        activity.getSystemService(BluetoothManager::class.java).adapter.getRemoteDevice(address)

    @RequiresApi(37)
    private fun associate(address: String, mine: Int, next: () -> Unit) {
        val manager = activity.getSystemService(CompanionDeviceManager::class.java)
        if (manager.myAssociations.any { it.deviceMacAddress?.toString().equals(address, ignoreCase = true) }) {
            return next()
        }
        val request = AssociationRequest.Builder()
            .addDeviceFilter(BluetoothDeviceFilter.Builder().setAddress(address).build())
            .setSingleDevice(true)
            .build()
        manager.associate(request, activity.mainExecutor, object : CompanionDeviceManager.Callback() {
            override fun onAssociationPending(intentSender: IntentSender) {
                if (mine != run) return
                val asked = attempt {
                    activity.startIntentSenderForResult(intentSender, REQUEST_CODE, null, 0, 0, 0)
                    true
                }
                if (!asked) finish(false)
            }

            override fun onAssociationCreated(associationInfo: AssociationInfo) {
                if (mine == run && done != null) next()
            }

            override fun onFailure(error: CharSequence?) {
                if (mine == run) finish(false)
            }
        })
    }

    @RequiresApi(37)
    private fun bondAndConnect(address: String, hasKey: Boolean, mine: Int) {
        val device = device(address)
        val proceed = {
            if (mine == run && done != null) finish(attempt { device.connect() == BluetoothStatusCodes.SUCCESS })
        }
        if (hasKey) return proceed()
        // The answer about the Classic bond comes as a broadcast; a phone that sends none is asked to connect anyway
        val watcher = object : BroadcastReceiver() {
            override fun onReceive(context: Context, intent: Intent) {
                val about = intent.getParcelableExtra(BluetoothDevice.EXTRA_DEVICE, BluetoothDevice::class.java)
                val state = intent.getIntExtra(BluetoothDevice.EXTRA_BOND_STATE, BluetoothDevice.ERROR)
                if (about?.address == address && state != BluetoothDevice.BOND_BONDING) proceed()
            }
        }
        bondWatcher = watcher
        activity.registerReceiver(
            watcher, IntentFilter(BluetoothDevice.ACTION_BOND_STATE_CHANGED), Context.RECEIVER_EXPORTED)
        val bonding = attempt { device.createBond(BluetoothDevice.TRANSPORT_BREDR) }
        if (bonding) main.postDelayed({ proceed() }, BOND_LIMIT_MS) else proceed()
    }

    /** False for whatever a phone maker's Bluetooth throws. */
    private fun attempt(call: () -> Boolean): Boolean = try {
        call()
    } catch (_: RuntimeException) {
        false
    }

    companion object {
        const val REQUEST_CODE = 0x50D
        private const val BOND_LIMIT_MS = 30_000L
    }
}
