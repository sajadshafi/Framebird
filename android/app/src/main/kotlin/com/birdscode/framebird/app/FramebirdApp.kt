package com.birdscode.framebird.app

import android.app.Application
import android.content.Context

class FramebirdApp : Application() {
    val controller by lazy { AppController(this) }
}

val Context.controller: AppController get() = (applicationContext as FramebirdApp).controller
