// A JSON object of plain values (RFC 8259: strings, numbers, true, false, null), enough for the
// template's assets/template.json (app/build.sh writes {"template": 3, "package": ..., ...}).
// Nested objects or arrays are not needed there and are refused, like anything malformed.
package dev.oot3dnative.builder;

import java.util.LinkedHashMap;
import java.util.Map;

final class Json {
    private final String s;
    private int p;

    private Json(String s) {
        this.s = s;
    }

    /** The object's members (String, Long, Double, Boolean or null values), or null if text is not one. */
    static Map<String, Object> object(String text) {
        try {
            final Json j = new Json(text);
            final Map<String, Object> m = j.parseObject();
            j.ws();
            return j.p == text.length() ? m : null;
        } catch (IllegalArgumentException | IndexOutOfBoundsException e) {
            return null;
        }
    }

    private void ws() {
        while (p < s.length() && " \t\r\n".indexOf(s.charAt(p)) >= 0) p++;
    }

    private void expect(char c) {
        ws();
        if (s.charAt(p) != c) throw new IllegalArgumentException("want " + c);
        p++;
    }

    private Map<String, Object> parseObject() {
        final Map<String, Object> m = new LinkedHashMap<>();
        expect('{');
        ws();
        if (s.charAt(p) == '}') {
            p++;
            return m;
        }
        while (true) {
            ws();
            final String k = parseString();
            expect(':');
            ws();
            if (m.containsKey(k)) throw new IllegalArgumentException("key twice");
            m.put(k, parseValue());
            ws();
            final char c = s.charAt(p++);
            if (c == '}') return m;
            if (c != ',') throw new IllegalArgumentException("want , or }");
        }
    }

    private Object parseValue() {
        final char c = s.charAt(p);
        if (c == '"') return parseString();
        if (s.startsWith("true", p)) {
            p += 4;
            return Boolean.TRUE;
        }
        if (s.startsWith("false", p)) {
            p += 5;
            return Boolean.FALSE;
        }
        if (s.startsWith("null", p)) {
            p += 4;
            return null;
        }
        final int a = p;
        if (s.charAt(p) == '-') p++;
        if (s.charAt(p) == '0') {
            p++;
        } else {
            digits();
        }
        boolean integer = true;
        if (p < s.length() && s.charAt(p) == '.') {
            p++;
            digits();
            integer = false;
        }
        if (p < s.length() && (s.charAt(p) == 'e' || s.charAt(p) == 'E')) {
            p++;
            if (s.charAt(p) == '+' || s.charAt(p) == '-') p++;
            digits();
            integer = false;
        }
        final String num = s.substring(a, p);
        if (integer) {
            try {
                return Long.parseLong(num);
            } catch (NumberFormatException e) {
                return Double.parseDouble(num);
            }
        }
        return Double.parseDouble(num);
    }

    private void digits() {
        final int a = p;
        while (p < s.length() && s.charAt(p) >= '0' && s.charAt(p) <= '9') p++;
        if (p == a) throw new IllegalArgumentException("want a digit");
    }

    private String parseString() {
        if (s.charAt(p) != '"') throw new IllegalArgumentException("want a string");
        p++;
        final StringBuilder b = new StringBuilder();
        while (true) {
            final char c = s.charAt(p++);
            if (c == '"') return b.toString();
            if (c < 0x20) throw new IllegalArgumentException("control character in a string");
            if (c != '\\') {
                b.append(c);
                continue;
            }
            final char e = s.charAt(p++);
            switch (e) {
                case '"': case '\\': case '/': b.append(e); break;
                case 'b': b.append('\b'); break;
                case 'f': b.append('\f'); break;
                case 'n': b.append('\n'); break;
                case 'r': b.append('\r'); break;
                case 't': b.append('\t'); break;
                case 'u':
                    b.append((char) Integer.parseInt(s.substring(p, p + 4), 16));
                    p += 4;
                    break;
                default: throw new IllegalArgumentException("bad escape");
            }
        }
    }
}
