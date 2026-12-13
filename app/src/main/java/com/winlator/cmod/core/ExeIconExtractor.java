package com.winlator.cmod.core;

import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Rect;
import android.util.Log;

import java.io.File;
import java.io.FileOutputStream;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;


public class ExeIconExtractor {

    private static final String TAG = "ExeIconExtractor";

    private static final ExecutorService executor = Executors.newSingleThreadExecutor();

    public static final int ICON_SIZE    = 256;
    public static final int COVER_WIDTH  = 600;
    public static final int COVER_HEIGHT = 900;


    public static boolean extractIcon(File exeFile, File destinationFile) {
        return extractAndSave(exeFile, destinationFile, false);
    }

    public static void extractAsync(File exeFile, File destinationFile, boolean isCover, Runnable onComplete) {
        executor.submit(() -> {
            boolean ok = extractAndSave(exeFile, destinationFile, isCover);
            if (ok && onComplete != null) onComplete.run();
        });
    }

    /**
     * Builds the 600x900 placeholder cover (blurred colour wash of the icon, vignette, icon with a
     * shadow in the middle) from an icon the caller already has, and writes it atomically so a
     * half-written file is never picked up by a tile. The icon is not recycled here.
     */
    public static boolean saveCoverFromIcon(Bitmap icon, File destinationFile) {
        if (icon == null || icon.isRecycled() || icon.getWidth() <= 0 || icon.getHeight() <= 0) return false;
        File parent = destinationFile.getParentFile();
        if (parent != null && !parent.exists() && !parent.mkdirs()) return false;
        File temp = new File(destinationFile.getPath() + ".tmp");
        Bitmap cover = null;
        try {
            cover = buildCover(icon);
            try (FileOutputStream out = new FileOutputStream(temp)) {
                if (!cover.compress(Bitmap.CompressFormat.PNG, 100, out)) return false;
            }
            if (temp.renameTo(destinationFile)) return true;
            destinationFile.delete();
            return temp.renameTo(destinationFile);
        } catch (Exception e) {
            Log.e(TAG, "[saveCoverFromIcon] " + e.getMessage(), e);
            return false;
        } finally {
            if (cover != null && !cover.isRecycled()) cover.recycle();
            if (temp.exists()) temp.delete();
        }
    }

    public static Bitmap extractBitmap(File exeFile) {
        try {
            return NativePe.icon(exeFile, DECODER);
        } catch (Exception e) {
            Log.e(TAG, "[extractBitmap] Unexpected exception for '" + exeFile.getName() + "': " + e.getMessage(), e);
            return null;
        }
    }


    private static boolean extractAndSave(File exeFile, File destinationFile, boolean isCover) {
        String label = isCover ? "cover" : "icon";

        if (exeFile == null) {
            Log.e(TAG, "[extractAndSave:" + label + "] exeFile is null");
            return false;
        }
        if (!exeFile.exists()) {
            Log.e(TAG, "[extractAndSave:" + label + "] File not found: " + exeFile.getAbsolutePath());
            return false;
        }
        if (!exeFile.canRead()) {
            Log.e(TAG, "[extractAndSave:" + label + "] No read permission: " + exeFile.getAbsolutePath());
            return false;
        }

        Log.d(TAG, "[extractAndSave:" + label + "] Starting for: " + exeFile.getName()
                + "  (" + exeFile.length() + " bytes)");

        Bitmap raw;
        try {
            raw = NativePe.icon(exeFile, DECODER);
        } catch (Exception e) {
            Log.e(TAG, "[extractAndSave:" + label + "] Exception during PE extraction: " + e.getMessage(), e);
            return false;
        }

        if (raw == null) {
            Log.w(TAG, "[extractAndSave:" + label + "] PE extraction returned null for: " + exeFile.getName()
                    + " — no icon found or format not supported");
            if (!isCover) return false;
            // Cover fallback: generate a 32x32 solid-color placeholder so the cover
            // pipeline still produces an image (dark blurred background + no icon).
            Log.d(TAG, "[extractAndSave:cover] Generating fallback solid-color cover");
            raw = Bitmap.createBitmap(32, 32, Bitmap.Config.ARGB_8888);
            raw.eraseColor(0xFF1A1A2E);
        }
        Log.d(TAG, "[extractAndSave:" + label + "] Raw bitmap obtained: "
                + raw.getWidth() + "x" + raw.getHeight());

        Bitmap result;
        try {
            if (isCover) {
                result = buildCover(raw);
            } else {
                result = Bitmap.createScaledBitmap(raw, ICON_SIZE, ICON_SIZE, true);
            }
        } catch (Exception e) {
            Log.e(TAG, "[extractAndSave:" + label + "] Failed to build final bitmap: " + e.getMessage(), e);
            if (!raw.isRecycled()) raw.recycle();
            return false;
        }

        File parentDir = destinationFile.getParentFile();
        if (parentDir != null && !parentDir.exists()) {
            boolean made = parentDir.mkdirs();
            if (!made) {
                Log.e(TAG, "[extractAndSave:" + label + "] Could not create output dir: "
                        + parentDir.getAbsolutePath());
                if (!raw.isRecycled()) raw.recycle();
                if (result != raw && !result.isRecycled()) result.recycle();
                return false;
            }
        }

        try (FileOutputStream out = new FileOutputStream(destinationFile)) {
            boolean compressed = result.compress(Bitmap.CompressFormat.PNG, 100, out);
            if (!compressed) {
                Log.e(TAG, "[extractAndSave:" + label + "] Bitmap.compress() returned false for: "
                        + destinationFile.getAbsolutePath());
                return false;
            }
            Log.d(TAG, "[extractAndSave:" + label + "] Saved OK -> "
                    + destinationFile.getAbsolutePath());
        } catch (Exception e) {
            Log.e(TAG, "[extractAndSave:" + label + "] Failed to write PNG to: "
                    + destinationFile.getAbsolutePath() + " — " + e.getMessage(), e);
            return false;
        } finally {
            if (!raw.isRecycled()) raw.recycle();
            if (result != raw && !result.isRecycled()) result.recycle();
        }

        return true;
    }


    private static Bitmap buildCover(Bitmap icon) {
        Bitmap cover = Bitmap.createBitmap(COVER_WIDTH, COVER_HEIGHT, Bitmap.Config.ARGB_8888);
        Canvas canvas = new Canvas(cover);

        Bitmap tiny   = Bitmap.createScaledBitmap(icon, 6, 6, true);
        Bitmap bgFill = Bitmap.createScaledBitmap(tiny, COVER_WIDTH, COVER_HEIGHT, true);
        tiny.recycle();
        canvas.drawBitmap(bgFill, 0, 0, null);
        bgFill.recycle();

        canvas.drawColor(0x99000000);

        android.graphics.RadialGradient vignette = new android.graphics.RadialGradient(
                COVER_WIDTH  / 2f,
                COVER_HEIGHT / 2f,
                Math.max(COVER_WIDTH, COVER_HEIGHT) * 0.72f,
                new int[]{ 0x00000000, 0x99000000 },
                new float[]{ 0.35f, 1.0f },
                android.graphics.Shader.TileMode.CLAMP);
        Paint vignettePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        vignettePaint.setShader(vignette);
        canvas.drawRect(0, 0, COVER_WIDTH, COVER_HEIGHT, vignettePaint);

        int idealDraw = (int) (Math.min(COVER_WIDTH, COVER_HEIGHT) * 0.72f);
        int srcSize   = Math.max(icon.getWidth(), icon.getHeight());
        int iconDraw  = (srcSize <= 32)
                ? Math.max(idealDraw / 2, (int) (Math.min(COVER_WIDTH, COVER_HEIGHT) * 0.40f))
                : idealDraw;

        int left = (COVER_WIDTH  - iconDraw) / 2;
        // A little above centre: library tiles darken the bottom third for the title and put the
        // menu button in the top-right corner, so the icon sits clear of both.
        int top  = (COVER_HEIGHT - iconDraw) / 2 - (int) (COVER_HEIGHT * 0.04f);

        Bitmap drawIcon = icon;
        if (srcSize < iconDraw) {
            int cur = srcSize;
            Bitmap stepped = icon;
            while (cur * 2 < iconDraw) {
                cur *= 2;
                Bitmap next = Bitmap.createScaledBitmap(stepped, cur, cur, true);
                if (stepped != icon) stepped.recycle();
                stepped = next;
            }
            drawIcon = stepped;
        }

        int shadowOff = Math.max(4, iconDraw / 18);
        Paint shadowPaint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
        shadowPaint.setColorFilter(new android.graphics.PorterDuffColorFilter(
                0xFF000000, android.graphics.PorterDuff.Mode.SRC_ATOP));
        shadowPaint.setAlpha(110);
        canvas.drawBitmap(drawIcon, null,
                new Rect(left + shadowOff, top + shadowOff,
                         left + iconDraw + shadowOff, top + iconDraw + shadowOff),
                shadowPaint);

        Paint iconPaint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
        canvas.drawBitmap(drawIcon, null,
                new Rect(left, top, left + iconDraw, top + iconDraw),
                iconPaint);

        if (drawIcon != icon) drawIcon.recycle();

        return cover;
    }

    private static final NativePe.Decoder<Bitmap> DECODER = new NativePe.Decoder<Bitmap>() {
        @Override public Bitmap png(byte[] data) {
            return BitmapFactory.decodeByteArray(data, 0, data.length);
        }

        @Override public Bitmap argb(int[] pixels, int width, int height) {
            return Bitmap.createBitmap(pixels, width, height, Bitmap.Config.ARGB_8888);
        }
    };
}
