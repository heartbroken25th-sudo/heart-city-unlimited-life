package com.heartcity.unlimitedlife

object NativeBridge {

    init {
        System.loadLibrary("native_renderer")
    }

    external fun onSurfaceCreated()

    external fun onSurfaceChanged(width: Int, height: Int)

    external fun onDrawFrame()
}
