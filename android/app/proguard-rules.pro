-keepclasseswithmembernames class * {
    native <methods>;
}

-keep class app.pigeon.PigeonBridge {
    void onNativeSnapshotChanged();
    void onNativeWebShareChanged();
    int openWebUploadSink(java.lang.String);
    void commitWebUploadSink(int);
    void abortWebUploadSink(int);
}
