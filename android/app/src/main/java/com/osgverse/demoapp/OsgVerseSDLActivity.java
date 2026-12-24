package com.osgverse.demoapp;

import android.os.Bundle;
import android.view.KeyEvent;

/**
 * The SDL activity used by the demo application.
 *
 * The Java classes of SDL (org.libsdl.app.*) are taken directly from the SDL2 source
 * tree that is used to build libSDL2.so (see java.srcDirs in build.gradle), so they
 * always match the native library. The names of the libraries to load are application
 * specific and are therefore set here.
 */
public class OsgVerseSDLActivity extends org.libsdl.app.SDLActivity {
    public static final String EXTRA_DEMO = "com.osgverse.demoapp.DEMO";
    public static final String DEMO_PBR = "pbr";
    public static final String DEMO_EARTH = "earth";
    public static final String DEMO_GAUSSIAN = "gaussian";

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        // MainActivity unpacks the assets in the background before this activity is started,
        // so this call only makes sure that they are there when the activity is restored
        // without going through MainActivity first (it is a no-op once they are unpacked).
        // The rendering itself is started by SDLActivity when the surface becomes ready,
        // which happens after onCreate() has returned
        AssetExtractor.extract(this);
    }

    @Override
    protected String[] getLibraries() {
        return new String[] {
            "SDL2",
            // The last entry is also used as the application entry point (see
            // SDLActivity.getMainSharedObject), so it has to be the bridge library
            "osgVerseAndroid"
        };
    }

    @Override
    protected String[] getArguments() {
        // The native side (main.cpp) chooses the scene from the first argument
        String demo = getIntent().getStringExtra(EXTRA_DEMO);
        if (demo == null || demo.isEmpty()) demo = DEMO_PBR;
        return new String[] { demo };
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        // SDL2 consumes the Android back key as a normal key event, which would keep the
        // activity open; finish it here so the demo returns to the selection screen and
        // SDL_main stops through the normal onDestroy() path
        if (event.getKeyCode() == KeyEvent.KEYCODE_BACK) {
            if (event.getAction() == KeyEvent.ACTION_UP) finish();
            return true;
        }
        return super.dispatchKeyEvent(event);
    }
}
