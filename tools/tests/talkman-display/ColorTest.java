package com.android.server.display.color;

import java.io.FileOutputStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;

/** Host checks of the Lumia colour code taken from display/patches. No phone data. */
public class ColorTest {
    static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }

    static void close(double a, double b, double eps, String what) {
        check(Math.abs(a - b) <= eps, what + ": " + a + " != " + b);
    }

    public static void main(String[] args) throws Exception {
        // Sliders as in the Windows application.
        close(LumiaColorProfileController.temperatureFromSlider(0), 4000, 0, "warm end");
        close(LumiaColorProfileController.temperatureFromSlider(4500), 6500, 0, "middle");
        close(LumiaColorProfileController.temperatureFromSlider(9000), 11000, 0, "cool end");

        // A made-up panel with sRGB primaries, written in the DPP file layout.
        final double[][] xyz = {{0, 0, 0}, {0.4124, 0.2126, 0.0193}, {0.3576, 0.7152, 0.1192},
                {0.1805, 0.0722, 0.9505}, {0.9505, 1.0, 1.089}};
        final int[] rgb = {0x000000, 0x0000ff, 0x00ff00, 0xff0000, 0xffffff};
        final ByteBuffer d = ByteBuffer.allocate(0xe0 + 20 * 5).order(ByteOrder.LITTLE_ENDIAN);
        d.putInt(0, 0xe0).putInt(4, 5).putShort(8, (short) 4).putInt(0x14, 0xACCAEAD5);
        for (int i = 0; i < 5; i++) {
            final int o = 0xe0 + 20 * i;
            d.putInt(o, rgb[i]).putInt(o + 16, 0x1ffff);
            for (int j = 0; j < 3; j++) d.putFloat(o + 4 + 4 * j, (float) (100 * xyz[i][j]));
        }
        try (FileOutputStream out = new FileOutputStream(args[0])) {
            out.write(d.array());
        }
        final double[][] panel = LumiaColorProfileController.readCalibration(args[0]);
        check(panel != null, "synthetic calibration is read");
        for (int r = 0; r < 3; r++) {
            for (int c = 0; c < 3; c++) close(panel[r][c], xyz[c + 1][r], 1e-6, "primaries");
        }
        check(LumiaColorProfileController.readCalibration(args[0] + ".missing") == null,
                "no file, no profile");

        // Every preset: white does not clip, and the fit keeps white exact.
        for (double[] p : new double[][] {{6500, 1, 25}, {7000, 1, 75}, {8300, 1, 50}}) {
            final double[][] m = LumiaColorProfileController.normalise(
                    LumiaColorProfileController.panelMatrix(panel, p[0], p[1], p[2]));
            final double[][] e = LumiaColorProfileController.fitEncoded(m);
            double max = 0;
            for (int r = 0; r < 3; r++) {
                final double lin = m[r][0] + m[r][1] + m[r][2];
                max = Math.max(max, lin);
                final double enc = lin <= 0.0031308 ? lin * 12.92
                        : 1.055 * Math.pow(Math.min(1, lin), 1 / 2.4) - 0.055;
                close(e[r][0] + e[r][1] + e[r][2], enc, 1e-9, "white");
            }
            close(max, 1, 1e-12, "brightest white channel");
        }

        // PCC coefficients as the kernel node takes them (Q15, row-major).
        final float[] id = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        check("32768 0 0 0 32768 0 0 0 32768".equals(PccMath.toPcc(id)), "identity");
        check(PccMath.saturationMatrix(1f)[0] == 1f && PccMath.saturationMatrix(1f)[1] == 0f,
                "saturation 1.0 is identity");
        final String[] boosted = PccMath.toPcc(PccMath.saturationMatrix(1.1f)).split(" ");
        check(boosted.length == 9, "nine values");
        for (int r = 0; r < 3; r++) {
            int sum = 0;
            for (int c = 0; c < 3; c++) sum += Integer.parseInt(boosted[3 * r + c]);
            close(sum, 32768, 1, "saturation keeps white");
        }
        final float[] offset = id.clone();
        offset[12] = 0.5f;
        check(PccMath.toPcc(offset) == null, "translation stays on the GPU");
        final float[] big = id.clone();
        big[0] = 5f;
        check(PccMath.toPcc(big) == null, "out of range stays on the GPU");
        big[0] = Float.NaN;
        check(PccMath.toPcc(big) == null, "NaN stays on the GPU");
        System.out.println("OK: Lumia colour profile math and PCC coefficients");
    }
}
