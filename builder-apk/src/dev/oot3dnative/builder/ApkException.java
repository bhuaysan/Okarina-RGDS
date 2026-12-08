package dev.oot3dnative.builder;

import java.io.IOException;

/** The builder refuses its input or its own output; the message names why. */
public final class ApkException extends IOException {
    private static final long serialVersionUID = 1L;

    public ApkException(String message) {
        super(message);
    }
}
