package com.android.server.display.color;
/** Records the matrix that the profile controller sets. */
public class DisplayTransformManager {
    public static final int LEVEL_COLOR_MATRIX_LUMIA_PROFILE = 275;
    float[] last;
    public void setColorMatrix(int level, float[] value) { last = value; }
}
