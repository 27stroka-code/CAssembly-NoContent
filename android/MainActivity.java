package com.nocontent.cassembly;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.view.View;
import android.webkit.ValueCallback;
import android.webkit.WebChromeClient;
import android.webkit.WebResourceRequest;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.TextView;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;

public final class MainActivity extends Activity {
    private static final int PICK_MOD = 1;
    private static final String ORIGIN = "https://cassembly.invalid/";
    private WebView view;
    private ValueCallback<Uri[]> pendingMod;

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        String html;
        try (InputStream input = getAssets().open("index.html");
             ByteArrayOutputStream output = new ByteArrayOutputStream()) {
            byte[] buffer = new byte[4096];
            int count;
            while ((count = input.read(buffer)) != -1) output.write(buffer, 0, count);
            html = new String(output.toByteArray(), StandardCharsets.UTF_8);
        } catch (IOException error) {
            TextView message = new TextView(this);
            message.setText("Could not open the packaged game.");
            setContentView(message);
            return;
        }
        view = new WebView(this);
        view.getSettings().setJavaScriptEnabled(true);
        view.getSettings().setDomStorageEnabled(true);
        view.getSettings().setAllowFileAccess(false);
        view.getSettings().setBlockNetworkLoads(true);
        view.setWebViewClient(new WebViewClient() {
            @Override public boolean shouldOverrideUrlLoading(WebView v, WebResourceRequest request) {
                if (request.isForMainFrame() && (ORIGIN + "exit").equals(request.getUrl().toString())) finish();
                return true;
            }
        });
        view.setWebChromeClient(new WebChromeClient() {
            @Override public boolean onShowFileChooser(WebView v, ValueCallback<Uri[]> callback,
                                                       FileChooserParams params) {
                finishPick(null);
                pendingMod = callback;
                Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT)
                    .addCategory(Intent.CATEGORY_OPENABLE).setType("*/*");
                try {
                    startActivityForResult(intent, PICK_MOD);
                    return true;
                } catch (ActivityNotFoundException error) {
                    finishPick(null);
                    return true;
                }
            }
        });
        setContentView(view);
        view.loadDataWithBaseURL(ORIGIN, html, "text/html", "UTF-8", null);
        immersive();
    }

    private void finishPick(Uri[] value) {
        if (pendingMod == null) return;
        ValueCallback<Uri[]> callback = pendingMod;
        pendingMod = null;
        callback.onReceiveValue(value);
    }

    @Override protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request == PICK_MOD) {
            Uri file = result == RESULT_OK && data != null ? data.getData() : null;
            finishPick(file == null ? null : new Uri[] {file});
        }
    }

    @Override protected void onPause() {
        if (view != null) {
            view.evaluateJavascript("if (window.forthMenu) window.forthMenu.suspend()", null);
            view.onPause();
        }
        super.onPause();
    }

    @Override public void onBackPressed() {
        if (view == null) {
            super.onBackPressed();
            return;
        }
        view.evaluateJavascript("!!window.forthMenu && window.forthMenu.back()", handled -> {
            if (!"true".equals(handled)) finish();
        });
    }

    @Override protected void onResume() {
        super.onResume();
        if (view != null) view.onResume();
        immersive();
    }

    @Override public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        if (focused) immersive();
    }

    @Override protected void onDestroy() {
        finishPick(null);
        if (view != null) view.destroy();
        super.onDestroy();
    }

    private void immersive() {
        getWindow().getDecorView().setSystemUiVisibility(
            View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION |
            View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY);
    }
}
