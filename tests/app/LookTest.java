// Host test of app/src/dev/oot3dnative/app/Look.java (the device screens' look, docs/builder.md
// "The look on the device"): every text colour stays readable (WCAG 2 contrast 4.5:1, the focus
// ring 3:1 as a non-text mark) on each panel over the darkest pixel of the stone the app really
// shows (app/ui/stone-light.jpg, read here), white on the accent too. Read-only text (FAINT) is
// disabled text, which WCAG does not hold to a ratio; it is not checked.
// Usage: java dev.oot3dnative.app.LookTest <stone-light.jpg>. Last line "PASS look".
package dev.oot3dnative.app;

import java.awt.image.BufferedImage;
import java.io.File;
import javax.imageio.ImageIO;

public final class LookTest {
    private static int failures;

    private static void atLeast(double ratio, double want, String what) {
        if (ratio >= want) return;
        System.out.printf("FAIL %s: %.2f:1, want %.1f:1%n", what, ratio, want);
        ++failures;
    }

    public static void main(String[] args) throws Exception {
        final BufferedImage stone = ImageIO.read(new File(args[0]));
        if (stone == null) {
            System.out.println("FAIL cannot read " + args[0]);
            System.exit(1);
        }
        int darkest = 0xFFFFFFFF, lightest = 0xFF000000;
        for (int y = 0; y < stone.getHeight(); ++y)
            for (int x = 0; x < stone.getWidth(); ++x) {
                final int c = stone.getRGB(x, y) | 0xFF000000;
                if (Look.luminance(c) < Look.luminance(darkest)) darkest = c;
                if (Look.luminance(c) > Look.luminance(lightest)) lightest = c;
            }
        // The stone is light: its darkest pixel is far from black, so dark text on it reads at all.
        atLeast(Look.contrast(darkest, 0xFF000000), 7, "the stone's darkest pixel against black");

        final int[] panels = {Look.HEADER, Look.CARD, Look.ROWS, Look.FOOTER};
        final String[] names = {"header", "card", "rows", "footer"};
        for (int i = 0; i < panels.length; ++i) {
            for (int ground : new int[] {darkest, lightest}) {
                final int bg = Look.over(panels[i], ground);
                final String on = names[i] + " over the stone's " + (ground == darkest ? "darkest" : "lightest");
                atLeast(Look.contrast(Look.TEXT, bg), 4.5, "TEXT on the " + on);
                atLeast(Look.contrast(Look.BODY, bg), 4.5, "BODY on the " + on);
                atLeast(Look.contrast(Look.DIM, bg), 4.5, "DIM on the " + on);
                atLeast(Look.contrast(Look.ACCENT_DARK, bg), 4.5, "ACCENT_DARK on the " + on);
                // A focused row or secondary button: its tint under the same text.
                final int focused = Look.over(Look.ACCENT_TINT, bg);
                atLeast(Look.contrast(Look.TEXT, focused), 4.5, "TEXT on a focused row, " + on);
                atLeast(Look.contrast(Look.DIM, focused), 4.5, "DIM on a focused row, " + on);
                // The chosen segment (its tint) and the invert's arrows (ACCENT_DARK), also on a
                // focused row.
                for (int under : new int[] {bg, focused}) {
                    final String where = (under == bg ? "" : "a focused row, ") + on;
                    atLeast(Look.contrast(Look.ACCENT_DARK, Look.over(Look.alpha(Look.ACCENT, 0.10), under)), 4.5,
                            "a chosen segment's text, " + where);
                }
                // The refusal's box on the card.
                final int alert = Look.over(Look.RED_FILL, bg);
                atLeast(Look.contrast(Look.RED, alert), 4.5, "RED in the refusal's box, " + on);
                atLeast(Look.contrast(Look.BODY, alert), 4.5, "BODY in the refusal's box, " + on);
                // The ring against what is around it (the panel outside, the white gap inside).
                atLeast(Look.contrast(Look.ACCENT_DARK, bg), 3, "the focus ring against the " + on);
            }
        }
        atLeast(Look.contrast(Look.ON_ACCENT, Look.ACCENT), 4.5, "a primary button's text on ACCENT");
        atLeast(Look.contrast(Look.ACCENT_DARK, 0xFFFFFFFF), 3, "the focus ring against its white gap");
        atLeast(Look.contrast(Look.ACCENT, Look.over(Look.TRACK, Look.over(Look.ROWS, darkest))), 3,
                "the bar's filled part against its empty part");

        // The helpers themselves.
        if (Look.over(0x80FFFFFF, 0xFF000000) != 0xFF808080 || Look.over(0xFF123456, 0xFFABCDEF) != 0xFF123456
                || Look.alpha(0xFF3F7A4A, 0.16) != 0x293F7A4A) {
            System.out.println("FAIL over/alpha");
            ++failures;
        }
        if (Math.abs(Look.contrast(0xFF000000, 0xFFFFFFFF) - 21) > 1e-9) {
            System.out.println("FAIL black on white is not 21:1");
            ++failures;
        }
        System.out.println(failures == 0 ? "PASS look" : "FAIL look");
        if (failures != 0) System.exit(1);
    }
}
