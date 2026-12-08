package android.view;
public class Surface {
    public static final int FRAME_RATE_COMPATIBILITY_DEFAULT = 0;
    public static final int FRAME_RATE_COMPATIBILITY_FIXED_SOURCE = 1;
    public static final int CHANGE_FRAME_RATE_ALWAYS = 1;
    public int strategy = -1;
    public boolean valid = true;
    public int calls, compatibility;
    public float value;
    public void setFrameRate(float fps, int mode, int strategy) {
        setFrameRate(fps, mode);
        this.strategy = strategy;
    }
    public boolean isValid() { return valid; }
    public void setFrameRate(float fps, int mode) { calls++; value = fps; compatibility = mode; }
}
