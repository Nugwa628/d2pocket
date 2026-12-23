package com.d2pocket.app;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Typeface;
import android.util.TypedValue;
import android.widget.Button;

/** A button that draws its own ring for the controller's focus, so that the system's focus has no part in it. */
final class SetupButton extends Button {
    private static final int GOLD = 0xFFC9AB70;
    private static final int GOLD_PRESSED = 0xFFE3CB99;
    private static final int DARK = 0xFF1A130D;
    private static final int DARK_PRESSED = 0xFF3A2C1C;
    private static final int TEXT = 0xFFEDDEBA;
    private static final int RING = 0xFFFFF3D0;

    private final Paint mPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final float mDp;
    private final boolean mMain;
    private boolean mRing;

    SetupButton(Context context, String text, boolean main) {
        super(context);
        mDp = getResources().getDisplayMetrics().density;
        mMain = main;
        setText(text);
        setAllCaps(false);
        setTextSize(TypedValue.COMPLEX_UNIT_SP, 16);
        setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        setTextColor(main ? DARK : TEXT);
        setBackground(null);
        setStateListAnimator(null);
        setFocusable(false);
        setMinWidth(0);
        setMinimumWidth(0);
        setMinHeight(0);
        setMinimumHeight(Math.round(56 * mDp));
        setPadding(Math.round(23 * mDp), Math.round(12 * mDp), Math.round(23 * mDp), Math.round(12 * mDp));
    }

    /** How far the ring stands out around the button's face. */
    static int margin(Context context) {
        return Math.round(5 * context.getResources().getDisplayMetrics().density);
    }

    void setRing(boolean ring) {
        mRing = ring;
        invalidate();
    }

    @Override
    protected void drawableStateChanged() {
        super.drawableStateChanged();
        invalidate();
    }

    @Override
    protected void onDraw(Canvas canvas) {
        float line = mMain ? 0 : 1.5f * mDp;
        float edge = margin(getContext()) + line / 2;
        if (mMain) {
            mPaint.setStyle(Paint.Style.FILL);
            mPaint.setColor(isPressed() ? GOLD_PRESSED : GOLD);
            canvas.drawRoundRect(edge, edge, getWidth() - edge, getHeight() - edge, 10 * mDp, 10 * mDp, mPaint);
        } else {
            if (isPressed()) {
                mPaint.setStyle(Paint.Style.FILL);
                mPaint.setColor(DARK_PRESSED);
                canvas.drawRoundRect(edge, edge, getWidth() - edge, getHeight() - edge, 10 * mDp, 10 * mDp, mPaint);
            }
            mPaint.setStyle(Paint.Style.STROKE);
            mPaint.setStrokeWidth(line);
            mPaint.setColor(GOLD);
            canvas.drawRoundRect(edge, edge, getWidth() - edge, getHeight() - edge, 10 * mDp, 10 * mDp, mPaint);
        }
        if (mRing) {
            mPaint.setStyle(Paint.Style.STROKE);
            mPaint.setStrokeWidth(3 * mDp);
            mPaint.setColor(RING);
            edge = 1.5f * mDp;
            canvas.drawRoundRect(edge, edge, getWidth() - edge, getHeight() - edge, 14 * mDp, 14 * mDp, mPaint);
        }
        super.onDraw(canvas);
    }
}
