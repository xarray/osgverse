package com.osgverse.demoapp;

import android.content.Intent;
import android.os.Bundle;
import android.app.Activity;
import android.view.View;
import android.widget.Button;
import android.widget.TextView;

public class MainActivity extends Activity {
    private Button _pbrButton;
    private Button _earthButton;
    private Button _gaussianButton;
    private TextView _statusText;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        setContentView(R.layout.activity_main);

        // The assets have to be unpacked to the application directory before anything is
        // rendered (see AssetExtractor), which takes a moment when the application runs for
        // the first time. It is done in the background to keep the user interface responsive,
        // and the buttons stay disabled until the files are complete
        _pbrButton = findViewById(R.id.pbrButton);
        _earthButton = findViewById(R.id.earthButton);
        _gaussianButton = findViewById(R.id.gaussianButton);
        _statusText = findViewById(R.id.statusText);
        _pbrButton.setEnabled(false);
        _earthButton.setEnabled(false);
        _gaussianButton.setEnabled(false);
        new Thread(new Runnable() {
            public void run() {
                AssetExtractor.extract(MainActivity.this);
                runOnUiThread(new Runnable() {
                    public void run() {
                        _statusText.setVisibility(View.GONE);
                        _pbrButton.setEnabled(true);
                        _earthButton.setEnabled(true);
                        _gaussianButton.setEnabled(true);
                    }
                });
            }
        }, "AssetExtractor").start();
    }

    private void startDemo(String demo) {
        Intent intent = new Intent(this, OsgVerseSDLActivity.class);
        intent.putExtra(OsgVerseSDLActivity.EXTRA_DEMO, demo);
        startActivity(intent);
    }

    public void startPbrDemo(View view) {
        startDemo(OsgVerseSDLActivity.DEMO_PBR);
    }

    public void startEarthDemo(View view) {
        startDemo(OsgVerseSDLActivity.DEMO_EARTH);
    }

    public void startGaussianDemo(View view) {
        startDemo(OsgVerseSDLActivity.DEMO_GAUSSIAN);
    }
}
