# flutter_reactive_ble talks to Dart in protobuf messages, whose fields protobuf-lite finds by name (reflection).
# The library ships the first rule itself; both stay here so that a library update cannot silently break release builds.
-keep class com.signify.hue.** { *; }
-keepclassmembers class * extends com.google.protobuf.GeneratedMessageLite { <fields>; }
