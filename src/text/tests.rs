//! Expected values that the stock `bun`, whose C++ these kernels replace, gave for these inputs.

use crate::*;

const LIMIT: usize = i32::MAX as usize;

fn utf16(text: &str) -> Vec<u16> {
    text.encode_utf16().collect()
}

fn latin1(text: &str) -> Option<Vec<u8>> {
    text.chars()
        .map(|c| u8::try_from(u32::from(c)).ok())
        .collect()
}

#[rustfmt::skip]
const WIDTHS: &[(&str, [usize; 6])] = &[
        ("", [0, 0, 0, 0, 0, 0]),
        ("hello", [5, 5, 5, 5, 5, 5]),
        ("\u{1b}[31mred\u{1b}[39m", [3, 11, 3, 11, 3, 11]),
        ("\u{1b}]8;;http://x\u{7}link\u{1b}]8;;\u{7}", [4, 20, 4, 20, 4, 20]),
        ("a\tb\u{0}c\u{7f}", [3, 3, 3, 3, 3, 3]),
        ("\u{4e2d}\u{6587}\u{5b57}\u{ff21}\u{ff71}", [9, 9, 9, 9, 9, 9]),
        ("\u{1f468}\u{200d}\u{1f469}\u{200d}\u{1f467}\u{200d}\u{1f466}", [2, 2, 2, 2, 8, 8]),
        ("\u{1f1f9}\u{1f1f7}", [2, 2, 2, 2, 4, 4]),
        ("\u{1f1f9}", [1, 1, 1, 1, 2, 2]),
        ("1\u{fe0f}\u{20e3}", [2, 2, 2, 2, 1, 3]),
        ("\u{a9}\u{fe0f}", [2, 2, 2, 2, 1, 3]),
        ("\u{2764}\u{fe0e}", [1, 1, 1, 1, 1, 3]),
        ("\u{2764}\u{fe0f}", [2, 2, 2, 2, 1, 3]),
        ("\u{1f44d}\u{1f3fd}", [2, 2, 2, 2, 4, 4]),
        ("e\u{301}", [1, 1, 1, 1, 1, 3]),
        ("\u{1100}\u{1161}\u{11a8}", [2, 2, 2, 2, 4, 4]),
        ("\u{915}\u{94d}\u{915}", [2, 2, 2, 2, 2, 2]),
        ("\u{a7}\u{b1}\u{ad}\u{2026}", [3, 3, 6, 6, 4, 8]),
        ("a\u{1b}[0m\u{301}", [1, 4, 1, 4, 1, 6]),
        ("\u{9b}31mx\u{9c}", [1, 4, 1, 4, 1, 4]),
        ("\u{1b}Pabc\u{1b}\\d\u{1b}_unterminated", [1, 19, 1, 19, 1, 19]),
        ("\u{1b}(Bx\u{1b}7y", [2, 5, 2, 5, 2, 5]),
        ("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\u{4e2d}\u{4e2d}\u{4e2d}\u{4e2d}\u{4e2d}\u{4e2d}\u{4e2d}\u{4e2d}\u{4e2d}\u{4e2d}\u{4e2d}\u{4e2d}\u{4e2d}\u{4e2d}\u{4e2d}\u{4e2d}\u{4e2d}\u{4e2d}\u{4e2d}\u{4e2d}", [80, 80, 80, 80, 80, 80]),
        ("\u{1b}[38;2;1;2;3mrgb\u{1b}[0m\u{1b}[38;2;1;2;3mrgb\u{1b}[0m\u{1b}[38;2;1;2;3mrgb\u{1b}[0m\u{1b}[38;2;1;2;3mrgb\u{1b}[0m", [12, 72, 12, 72, 12, 72]),
        ("\u{1f600}\u{20000}\u{3000}\u{200b}\u{feff}", [6, 6, 6, 6, 6, 6]),
];

#[rustfmt::skip]
const STRIPPED: &[(&str, &str)] = &[
        ("plain", "plain"),
        ("\u{1b}[31mred\u{1b}[39m plain", "red plain"),
        ("\u{1b}]8;;u\u{7}x\u{1b}]8;;\u{7}", "x"),
        ("a\u{9c}b", "a\u{9c}b"),
        ("a\u{9c}b\u{1b}[1mc", "a\u{9c}bc"),
        ("\u{1b}", ""),
        ("a\u{1b}P never ends", "a"),
        ("\u{1b}\u{1b}[1mx", "x"),
        ("\u{4e2d}\u{1b}[31m\u{6587}\u{1b}[0m", "\u{4e2d}\u{6587}"),
        ("\u{1b}[1\u{18}m", "m"),
        ("xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx\u{1b}[2Kyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyy", "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyy"),
];

#[rustfmt::skip]
const ESCAPED: &[(&str, &str)] = &[
        ("", ""),
        ("plain", "plain"),
        ("<a href='x'>&\"</a>", "&lt;a href=&#x27;x&#x27;&gt;&amp;&quot;&lt;/a&gt;"),
        ("&", "&amp;"),
        ("\u{4e2d}<\u{6587}>", "\u{4e2d}&lt;\u{6587}&gt;"),
        ("xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx<yyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyy&\"'", "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx&lt;yyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyy&amp;&quot;&#x27;"),
        ("\u{e9}>\u{e9}>\u{e9}>\u{e9}>\u{e9}>\u{e9}>\u{e9}>\u{e9}>\u{e9}>\u{e9}>\u{e9}>\u{e9}>\u{e9}>\u{e9}>\u{e9}>\u{e9}>\u{e9}>\u{e9}>\u{e9}>\u{e9}>", "\u{e9}&gt;\u{e9}&gt;\u{e9}&gt;\u{e9}&gt;\u{e9}&gt;\u{e9}&gt;\u{e9}&gt;\u{e9}&gt;\u{e9}&gt;\u{e9}&gt;\u{e9}&gt;\u{e9}&gt;\u{e9}&gt;\u{e9}&gt;\u{e9}&gt;\u{e9}&gt;\u{e9}&gt;\u{e9}&gt;\u{e9}&gt;\u{e9}&gt;"),
];

#[rustfmt::skip]
const WRAPPED: &[(&str, usize, [bool; 4], &str)] = &[
        ("hello world this is a test", 5, [false, true, true, true], "hello\nworld\nthis\nis a\ntest"),
        ("hello world this is a test", 7, [true, true, true, true], "hello\nworld\nthis is\na test"),
        ("hello world this is a test", 4, [false, false, false, true], "hell\no wo\nrld \nthis\n is \na te\nst"),
        ("\u{1b}[31mred words that wrap\u{1b}[39m plain", 5, [false, true, true, true], "\u{1b}[31mred\u{1b}[39m\n\u{1b}[31mwords\u{1b}[39m\n\u{1b}[31mthat\u{1b}[39m\n\u{1b}[31mwrap\u{1b}[39m\nplain"),
        ("\u{1b}[31mred words that wrap\u{1b}[39m plain", 7, [true, true, true, true], "\u{1b}[31mred\u{1b}[39m\n\u{1b}[31mwords\u{1b}[39m\n\u{1b}[31mthat\u{1b}[39m\n\u{1b}[31mwrap\u{1b}[39m\nplain"),
        ("\u{1b}[31mred words that wrap\u{1b}[39m plain", 4, [false, false, false, true], "\u{1b}[31mred \u{1b}[39m\n\u{1b}[31mword\u{1b}[39m\n\u{1b}[31ms th\u{1b}[39m\n\u{1b}[31mat w\u{1b}[39m\n\u{1b}[31mrap\u{1b}[39m \nplai\nn"),
        ("\u{1b}]8;;http://x\u{7}a linked sentence\u{1b}]8;;\u{7}", 5, [false, true, true, true], "\u{1b}]8;;http://x\u{7}a\u{1b}]8;;\u{7}\n\u{1b}]8;;http://x\u{7}linked\u{1b}]8;;\u{7}\n\u{1b}]8;;http://x\u{7}sentence\u{1b}]8;;\u{7}"),
        ("\u{1b}]8;;http://x\u{7}a linked sentence\u{1b}]8;;\u{7}", 7, [true, true, true, true], "\u{1b}]8;;http://x\u{7}a\u{1b}]8;;\u{7}\n\u{1b}]8;;http://x\u{7}linked\u{1b}]8;;\u{7}\n\u{1b}]8;;http://x\u{7}sentenc\u{1b}]8;;\u{7}\n\u{1b}]8;;http://x\u{7}e\u{1b}]8;;\u{7}"),
        ("\u{1b}]8;;http://x\u{7}a linked sentence\u{1b}]8;;\u{7}", 4, [false, false, false, true], "\u{1b}]8;;http://x\u{7}a li\u{1b}]8;;\u{7}\n\u{1b}]8;;http://x\u{7}nked\u{1b}]8;;\u{7}\n\u{1b}]8;;http://x\u{7} sen\u{1b}]8;;\u{7}\n\u{1b}]8;;http://x\u{7}tenc\u{1b}]8;;\u{7}\n\u{1b}]8;;http://x\u{7}e\u{1b}]8;;\u{7}"),
        ("   padded   out   ", 5, [false, true, true, true], "padded\nout"),
        ("   padded   out   ", 7, [true, true, true, true], "padded\nout"),
        ("   padded   out   ", 4, [false, false, false, true], "   p\nadde\nd   \nout \n  "),
        ("supercalifragilistic", 5, [false, true, true, true], "supercalifragilistic"),
        ("supercalifragilistic", 7, [true, true, true, true], "superca\nlifragi\nlistic"),
        ("supercalifragilistic", 4, [false, false, false, true], "supe\nrcal\nifra\ngili\nstic"),
        ("\u{4e2d}\u{6587}\u{5b57}\u{4e2d}\u{6587}\u{5b57} ab", 5, [false, true, true, true], "\u{4e2d}\u{6587}\u{5b57}\u{4e2d}\u{6587}\u{5b57}\nab"),
        ("\u{4e2d}\u{6587}\u{5b57}\u{4e2d}\u{6587}\u{5b57} ab", 7, [true, true, true, true], "\u{4e2d}\u{6587}\u{5b57}\n\u{4e2d}\u{6587}\u{5b57}\nab"),
        ("\u{4e2d}\u{6587}\u{5b57}\u{4e2d}\u{6587}\u{5b57} ab", 4, [false, false, false, true], "\u{4e2d}\u{6587}\n\u{5b57}\u{4e2d}\n\u{6587}\u{5b57}\n ab"),
        ("one\r\ntwo\rthree\nfour", 5, [false, true, true, true], "one\ntwo\nthree\nfour"),
        ("one\r\ntwo\rthree\nfour", 7, [true, true, true, true], "one\ntwo\nthree\nfour"),
        ("one\r\ntwo\rthree\nfour", 4, [false, false, false, true], "one\ntwo\nthre\ne\nfour"),
        ("a\u{301} b\u{301} \u{1f468}\u{200d}\u{1f469}\u{200d}\u{1f467} ok", 5, [false, true, true, true], "a\u{301} b\u{301}\n\u{1f468}\u{200d}\u{1f469}\u{200d}\u{1f467} ok"),
        ("a\u{301} b\u{301} \u{1f468}\u{200d}\u{1f469}\u{200d}\u{1f467} ok", 7, [true, true, true, true], "a\u{301} b\u{301} \u{1f468}\u{200d}\u{1f469}\u{200d}\u{1f467}\nok"),
        ("a\u{301} b\u{301} \u{1f468}\u{200d}\u{1f469}\u{200d}\u{1f467} ok", 4, [false, false, false, true], "a\u{301} b\u{301} \n\u{1f468}\u{200d}\u{1f469}\u{200d}\u{1f467} o\nk"),
        ("\u{1b}[1mbold\u{1b}[22m \u{1b}[99mu\u{1b}[0m z", 5, [false, true, true, true], "\u{1b}[1mbold\u{1b}[22m\n\u{1b}[99mu\u{1b}[0m z"),
        ("\u{1b}[1mbold\u{1b}[22m \u{1b}[99mu\u{1b}[0m z", 7, [true, true, true, true], "\u{1b}[1mbold\u{1b}[22m \u{1b}[99mu\u{1b}[0m\nz"),
        ("\u{1b}[1mbold\u{1b}[22m \u{1b}[99mu\u{1b}[0m z", 4, [false, false, false, true], "\u{1b}[1mbold\u{1b}[22m\n \u{1b}[99mu\u{1b}[0m z"),
        ("", 5, [false, true, true, true], ""),
        ("", 7, [true, true, true, true], ""),
        ("", 4, [false, false, false, true], ""),
        ("\u{a7}\u{a7}\u{a7} \u{a7}\u{a7}\u{a7} \u{a7}\u{a7}\u{a7}", 6, [false, true, true, false], "\u{a7}\u{a7}\u{a7}\n\u{a7}\u{a7}\u{a7}\n\u{a7}\u{a7}\u{a7}"),
        ("no columns", 0, [false, true, true, true], "no columns"),
];

#[rustfmt::skip]
const SLICED: &[(&str, f64, f64, &str, bool, &str)] = &[
        ("hello world", 0.0, 4.0, "", true, "hell"),
        ("hello world", 2.0, 7.0, "", true, "llo w"),
        ("hello world", -5.0, f64::INFINITY, "", true, "world"),
        ("hello world", 1.0, -2.0, "", true, "ello wor"),
        ("hello world", 3.0, 100.0, "", true, "lo world"),
        ("hello world", 2.0, 8.0, "\u{2026}", true, "\u{2026}lo w\u{2026}"),
        ("hello world", 0.0, 5.0, "...", true, "he..."),
        ("hello world", -4.0, f64::INFINITY, "\u{2026}", true, "\u{2026}rld"),
        ("\u{1b}[31mhello\u{1b}[39m world", 0.0, 4.0, "", true, "\u{1b}[31mhell\u{1b}[39m"),
        ("\u{1b}[31mhello\u{1b}[39m world", 2.0, 7.0, "", true, "\u{1b}[31mllo\u{1b}[39m w"),
        ("\u{1b}[31mhello\u{1b}[39m world", -5.0, f64::INFINITY, "", true, "world"),
        ("\u{1b}[31mhello\u{1b}[39m world", 1.0, -2.0, "", true, "\u{1b}[31mello\u{1b}[39m wor"),
        ("\u{1b}[31mhello\u{1b}[39m world", 3.0, 100.0, "", true, "\u{1b}[31mlo\u{1b}[39m world"),
        ("\u{1b}[31mhello\u{1b}[39m world", 2.0, 8.0, "\u{2026}", true, "\u{1b}[31m\u{2026}lo\u{1b}[39m w\u{2026}"),
        ("\u{1b}[31mhello\u{1b}[39m world", 0.0, 5.0, "...", true, "\u{1b}[31mhe...\u{1b}[39m"),
        ("\u{1b}[31mhello\u{1b}[39m world", -4.0, f64::INFINITY, "\u{2026}", true, "\u{2026}rld"),
        ("\u{1b}]8;;http://x\u{7}link text\u{1b}]8;;\u{7} tail", 0.0, 4.0, "", true, "\u{1b}]8;;http://x\u{7}link\u{1b}]8;;\u{7}"),
        ("\u{1b}]8;;http://x\u{7}link text\u{1b}]8;;\u{7} tail", 2.0, 7.0, "", true, "\u{1b}]8;;http://x\u{7}nk te\u{1b}]8;;\u{7}"),
        ("\u{1b}]8;;http://x\u{7}link text\u{1b}]8;;\u{7} tail", -5.0, f64::INFINITY, "", true, " tail"),
        ("\u{1b}]8;;http://x\u{7}link text\u{1b}]8;;\u{7} tail", 1.0, -2.0, "", true, "\u{1b}]8;;http://x\u{7}ink text\u{1b}]8;;\u{7} ta"),
        ("\u{1b}]8;;http://x\u{7}link text\u{1b}]8;;\u{7} tail", 3.0, 100.0, "", true, "\u{1b}]8;;http://x\u{7}k text\u{1b}]8;;\u{7} tail"),
        ("\u{1b}]8;;http://x\u{7}link text\u{1b}]8;;\u{7} tail", 2.0, 8.0, "\u{2026}", true, "\u{2026}\u{1b}]8;;http://x\u{7}k te\u{1b}]8;;\u{7}\u{2026}"),
        ("\u{1b}]8;;http://x\u{7}link text\u{1b}]8;;\u{7} tail", 0.0, 5.0, "...", true, "\u{1b}]8;;http://x\u{7}li\u{1b}]8;;\u{7}..."),
        ("\u{1b}]8;;http://x\u{7}link text\u{1b}]8;;\u{7} tail", -4.0, f64::INFINITY, "\u{2026}", true, "\u{2026}ail"),
        ("\u{4e2d}\u{6587}\u{5b57}\u{7b26}\u{4e32}\u{4e2d}\u{6587}", 0.0, 4.0, "", true, "\u{4e2d}\u{6587}"),
        ("\u{4e2d}\u{6587}\u{5b57}\u{7b26}\u{4e32}\u{4e2d}\u{6587}", 2.0, 7.0, "", true, "\u{6587}\u{5b57}\u{7b26}"),
        ("\u{4e2d}\u{6587}\u{5b57}\u{7b26}\u{4e32}\u{4e2d}\u{6587}", -5.0, f64::INFINITY, "", true, "\u{4e2d}\u{6587}"),
        ("\u{4e2d}\u{6587}\u{5b57}\u{7b26}\u{4e32}\u{4e2d}\u{6587}", 1.0, -2.0, "", true, "\u{6587}\u{5b57}\u{7b26}\u{4e32}\u{4e2d}"),
        ("\u{4e2d}\u{6587}\u{5b57}\u{7b26}\u{4e32}\u{4e2d}\u{6587}", 3.0, 100.0, "", true, "\u{5b57}\u{7b26}\u{4e32}\u{4e2d}\u{6587}"),
        ("\u{4e2d}\u{6587}\u{5b57}\u{7b26}\u{4e32}\u{4e2d}\u{6587}", 2.0, 8.0, "\u{2026}", true, "\u{2026}\u{5b57}\u{7b26}\u{2026}"),
        ("\u{4e2d}\u{6587}\u{5b57}\u{7b26}\u{4e32}\u{4e2d}\u{6587}", 0.0, 5.0, "...", true, "\u{4e2d}..."),
        ("\u{4e2d}\u{6587}\u{5b57}\u{7b26}\u{4e32}\u{4e2d}\u{6587}", -4.0, f64::INFINITY, "\u{2026}", true, "\u{2026}\u{6587}"),
        ("a\u{1f468}\u{200d}\u{1f469}\u{200d}\u{1f467}b\u{1f44d}\u{1f3fd}cd", 0.0, 4.0, "", true, "a\u{1f468}\u{200d}\u{1f469}\u{200d}\u{1f467}b"),
        ("a\u{1f468}\u{200d}\u{1f469}\u{200d}\u{1f467}b\u{1f44d}\u{1f3fd}cd", 2.0, 7.0, "", true, "b\u{1f44d}\u{1f3fd}c"),
        ("a\u{1f468}\u{200d}\u{1f469}\u{200d}\u{1f467}b\u{1f44d}\u{1f3fd}cd", -5.0, f64::INFINITY, "", true, "b\u{1f44d}\u{1f3fd}cd"),
        ("a\u{1f468}\u{200d}\u{1f469}\u{200d}\u{1f467}b\u{1f44d}\u{1f3fd}cd", 1.0, -2.0, "", true, "\u{1f468}\u{200d}\u{1f469}\u{200d}\u{1f467}b\u{1f44d}\u{1f3fd}"),
        ("a\u{1f468}\u{200d}\u{1f469}\u{200d}\u{1f467}b\u{1f44d}\u{1f3fd}cd", 3.0, 100.0, "", true, "b\u{1f44d}\u{1f3fd}cd"),
        ("a\u{1f468}\u{200d}\u{1f469}\u{200d}\u{1f467}b\u{1f44d}\u{1f3fd}cd", 2.0, 8.0, "\u{2026}", true, "\u{2026}b\u{1f44d}\u{1f3fd}cd"),
        ("a\u{1f468}\u{200d}\u{1f469}\u{200d}\u{1f467}b\u{1f44d}\u{1f3fd}cd", 0.0, 5.0, "...", true, "a\u{1f468}\u{200d}\u{1f469}\u{200d}\u{1f467}..."),
        ("a\u{1f468}\u{200d}\u{1f469}\u{200d}\u{1f467}b\u{1f44d}\u{1f3fd}cd", -4.0, f64::INFINITY, "\u{2026}", true, "\u{2026}cd"),
        ("\u{1b}[1m\u{1b}[38;5;196mbold red\u{1b}[0m end", 0.0, 4.0, "", true, "\u{1b}[1m\u{1b}[38;5;196mbold\u{1b}[39m\u{1b}[22m"),
        ("\u{1b}[1m\u{1b}[38;5;196mbold red\u{1b}[0m end", 2.0, 7.0, "", true, "\u{1b}[1m\u{1b}[38;5;196mld re\u{1b}[39m\u{1b}[22m"),
        ("\u{1b}[1m\u{1b}[38;5;196mbold red\u{1b}[0m end", -5.0, f64::INFINITY, "", true, "\u{1b}[1m\u{1b}[38;5;196md\u{1b}[0m end"),
        ("\u{1b}[1m\u{1b}[38;5;196mbold red\u{1b}[0m end", 1.0, -2.0, "", true, "\u{1b}[1m\u{1b}[38;5;196mold red\u{1b}[0m e"),
        ("\u{1b}[1m\u{1b}[38;5;196mbold red\u{1b}[0m end", 3.0, 100.0, "", true, "\u{1b}[1m\u{1b}[38;5;196md red\u{1b}[0m end"),
        ("\u{1b}[1m\u{1b}[38;5;196mbold red\u{1b}[0m end", 2.0, 8.0, "\u{2026}", true, "\u{1b}[1m\u{1b}[38;5;196m\u{2026}d re\u{2026}\u{1b}[39m\u{1b}[22m"),
        ("\u{1b}[1m\u{1b}[38;5;196mbold red\u{1b}[0m end", 0.0, 5.0, "...", true, "\u{1b}[1m\u{1b}[38;5;196mbo...\u{1b}[39m\u{1b}[22m"),
        ("\u{1b}[1m\u{1b}[38;5;196mbold red\u{1b}[0m end", -4.0, f64::INFINITY, "\u{2026}", true, "\u{2026}end"),
        ("\u{1b}[38:2::1:2:3mcolon\u{1b}[0m", 0.0, 4.0, "", true, "\u{1b}[38:2::1:2:3mcolo\u{1b}[39m"),
        ("\u{1b}[38:2::1:2:3mcolon\u{1b}[0m", 2.0, 7.0, "", true, "\u{1b}[38:2::1:2:3mlon\u{1b}[0m"),
        ("\u{1b}[38:2::1:2:3mcolon\u{1b}[0m", -5.0, f64::INFINITY, "", true, "\u{1b}[38:2::1:2:3mcolon\u{1b}[0m"),
        ("\u{1b}[38:2::1:2:3mcolon\u{1b}[0m", 1.0, -2.0, "", true, "\u{1b}[38:2::1:2:3mol\u{1b}[39m"),
        ("\u{1b}[38:2::1:2:3mcolon\u{1b}[0m", 3.0, 100.0, "", true, "\u{1b}[38:2::1:2:3mon\u{1b}[0m"),
        ("\u{1b}[38:2::1:2:3mcolon\u{1b}[0m", 2.0, 8.0, "\u{2026}", true, "\u{1b}[38:2::1:2:3m\u{2026}on\u{1b}[0m"),
        ("\u{1b}[38:2::1:2:3mcolon\u{1b}[0m", 0.0, 5.0, "...", true, "\u{1b}[38:2::1:2:3mcolon\u{1b}[0m"),
        ("\u{1b}[38:2::1:2:3mcolon\u{1b}[0m", -4.0, f64::INFINITY, "\u{2026}", true, "\u{1b}[38:2::1:2:3m\u{2026}lon\u{1b}[0m"),
        ("\u{9b}31mc1\u{9b}39m tail", 0.0, 4.0, "", true, "\u{9b}31mc1\u{9b}39m t"),
        ("\u{9b}31mc1\u{9b}39m tail", 2.0, 7.0, "", true, " tail"),
        ("\u{9b}31mc1\u{9b}39m tail", -5.0, f64::INFINITY, "", true, " tail"),
        ("\u{9b}31mc1\u{9b}39m tail", 1.0, -2.0, "", true, "\u{9b}31m1\u{9b}39m ta"),
        ("\u{9b}31mc1\u{9b}39m tail", 3.0, 100.0, "", true, "tail"),
        ("\u{9b}31mc1\u{9b}39m tail", 2.0, 8.0, "\u{2026}", true, "\u{2026}tail"),
        ("\u{9b}31mc1\u{9b}39m tail", 0.0, 5.0, "...", true, "\u{9b}31mc1\u{9b}39m..."),
        ("\u{9b}31mc1\u{9b}39m tail", -4.0, f64::INFINITY, "\u{2026}", true, "\u{2026}ail"),
        ("line\r\nbreak e\u{301} x", 0.0, 4.0, "", true, "line"),
        ("line\r\nbreak e\u{301} x", 2.0, 7.0, "", true, "ne\r\nbre"),
        ("line\r\nbreak e\u{301} x", -5.0, f64::INFINITY, "", true, "k e\u{301} x"),
        ("line\r\nbreak e\u{301} x", 1.0, -2.0, "", true, "ine\r\nbreak e\u{301}"),
        ("line\r\nbreak e\u{301} x", 3.0, 100.0, "", true, "e\r\nbreak e\u{301} x"),
        ("line\r\nbreak e\u{301} x", 2.0, 8.0, "\u{2026}", true, "\u{2026}e\r\nbre\u{2026}"),
        ("line\r\nbreak e\u{301} x", 0.0, 5.0, "...", true, "li..."),
        ("line\r\nbreak e\u{301} x", -4.0, f64::INFINITY, "\u{2026}", true, "\u{2026}e\u{301} x"),
        ("\u{a7}\u{a7}\u{a7}\u{a7}\u{a7}\u{a7}", 1.0, 7.0, "", false, "\u{a7}\u{a7}\u{a7}"),
        ("abc", 5.0, 9.0, "\u{2026}", true, ""),
        ("abcdef", 2.0, 3.0, "\u{2026}", true, "\u{2026}"),
        ("xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx", 10.0, 40.0, "\u{bb}", true, "\u{bb}xxxxxxxxxxxxxxxxxxxxxxxxxxxx\u{bb}"),
];

fn decode(units: Vec<u16>) -> String {
    String::from_utf16(&units).unwrap()
}

fn widen(units: &[u8]) -> Vec<u16> {
    units.iter().map(|&unit| u16::from(unit)).collect()
}

#[test]
fn widths_in_both_encodings() {
    for &(text, expected) in WIDTHS {
        let wide = utf16(text);
        let found = [
            utf16_width(&wide, false, false),
            utf16_width(&wide, true, false),
            utf16_width(&wide, false, true),
            utf16_width(&wide, true, true),
            per_code_point_width(&wide, false, false),
            per_code_point_width(&wide, true, true),
        ];
        assert_eq!(found, expected, "{text:?}");
        if let Some(narrow) = latin1(text) {
            let found = [
                latin1_width(&narrow, false, false),
                latin1_width(&narrow, true, false),
                latin1_width(&narrow, false, true),
                latin1_width(&narrow, true, true),
                per_code_point_width(&narrow, false, false),
                per_code_point_width(&narrow, true, true),
            ];
            assert_eq!(found, expected, "latin1 {text:?}");
        }
    }
}

#[test]
fn strips() {
    for &(text, expected) in STRIPPED {
        let wide = utf16(text);
        let found = strip_ansi(&wide, LIMIT).unwrap().unwrap_or(wide);
        assert_eq!(decode(found), expected, "{text:?}");
        if let Some(narrow) = latin1(text) {
            let found = strip_ansi(&narrow, LIMIT).unwrap().unwrap_or(narrow);
            assert_eq!(decode(widen(&found)), expected, "latin1 {text:?}");
        }
    }
    assert_eq!(strip_ansi(b"plain", LIMIT), Ok(None));
    assert_eq!(strip_ansi(b"a\x9cb", LIMIT), Ok(None));
    assert_eq!(strip_ansi(b"\x1b[1mlong", 4), Err(OutOfMemory));
}

#[test]
fn escapes() {
    for &(text, expected) in ESCAPED {
        let wide = utf16(text);
        let found = escape_html(&wide, LIMIT).unwrap().unwrap_or(wide);
        assert_eq!(decode(found), expected, "{text:?}");
        if let Some(narrow) = latin1(text) {
            let found = escape_html(&narrow, LIMIT).unwrap().unwrap_or(narrow);
            assert_eq!(decode(widen(&found)), expected, "latin1 {text:?}");
        }
    }
    assert_eq!(escape_html(b"<<<<", 15), Err(OutOfMemory));
    assert_eq!(
        escape_html(b"<<<<", 16),
        Ok(Some(b"&lt;&lt;&lt;&lt;".to_vec()))
    );
}

#[test]
fn wraps() {
    for &(text, columns, [hard, word_wrap, trim, ambiguous_is_narrow], expected) in WRAPPED {
        let options = WrapOptions {
            hard,
            word_wrap,
            trim,
            ambiguous_is_narrow,
        };
        let wide = utf16(text);
        let found = wrap_ansi(&wide, columns, options, LIMIT)
            .unwrap()
            .unwrap_or(wide);
        assert_eq!(decode(found), expected, "{text:?} {columns}");
        if let Some(narrow) = latin1(text) {
            let found = wrap_ansi(&narrow, columns, options, LIMIT)
                .unwrap()
                .unwrap_or(narrow);
            assert_eq!(decode(widen(&found)), expected, "latin1 {text:?} {columns}");
        }
    }
}

#[test]
fn wrap_fails_past_the_limit() {
    let mut text = b"\x1b]8;;http://example.com/".to_vec();
    text.extend(std::iter::repeat_n(b'a', 1000));
    text.push(0x07);
    text.extend_from_slice(&b"a ".repeat(64));
    let options = WrapOptions {
        hard: false,
        word_wrap: true,
        trim: true,
        ambiguous_is_narrow: true,
    };
    assert_eq!(wrap_ansi(&text, 1, options, 8192), Err(OutOfMemory));
    assert!(wrap_ansi(&text, 1, options, LIMIT).unwrap().unwrap().len() > 64 * 1000);
}

const SMALL_LIMIT: usize = 64 * 1024;

fn wrapped_len<T: Unit>(text: &[T], columns: usize, options: WrapOptions) -> Option<usize> {
    match wrap_ansi(text, columns, options, SMALL_LIMIT) {
        Ok(found) => Some(found.map_or(text.len(), |units| units.len())),
        Err(OutOfMemory) => None,
    }
}

fn options(hard: bool, word_wrap: bool) -> WrapOptions {
    WrapOptions {
        hard,
        word_wrap,
        trim: true,
        ambiguous_is_narrow: true,
    }
}

#[test]
fn the_list_of_rows_is_bounded() {
    let words = |count| "a ".repeat(count).into_bytes();
    let wide_words = |count| utf16(&"\u{3042} ".repeat(count));
    let soft = options(false, true);
    assert_eq!(wrapped_len(&words(2048), 1, soft), Some(4095));
    assert_eq!(wrapped_len(&words(2049), 1, soft), None);
    assert_eq!(wrapped_len(&wide_words(2048), 2, soft), Some(4095));
    assert_eq!(wrapped_len(&wide_words(2049), 2, soft), None);
    assert_eq!(wrapped_len(&words(3000), 1, options(false, false)), None);
    assert_eq!(
        wrapped_len(&b"bb ".repeat(1500), 1, options(true, true)),
        None
    );
    assert_eq!(
        wrapped_len(&b"a".repeat(3000), 1, options(true, true)),
        None
    );
    assert_eq!(
        wrapped_len(&b"a".repeat(3000), 1, options(false, false)),
        None
    );
    assert_eq!(wrapped_len(&words(2048).repeat(2), 4096, soft), Some(8191));
    let lines = b"a a\n".repeat(3000);
    assert_eq!(wrapped_len(&lines, 1, soft), Some(12000));
}

#[test]
fn one_row_is_bounded() {
    let soft = options(false, true);
    assert_eq!(wrapped_len(&b"a".repeat(65536), 70000, soft), Some(65536));
    assert_eq!(wrapped_len(&b"a".repeat(65537), 70000, soft), None);
    let wide = |count| utf16(&"\u{3042}".repeat(count));
    assert_eq!(wrapped_len(&wide(32768), 70000, soft), Some(32768));
    assert_eq!(wrapped_len(&wide(32769), 70000, soft), None);

    let hard = options(true, true);
    let escapes = utf16(&format!("{}{}", "\x1b[31m".repeat(6600), "a".repeat(11)));
    assert_eq!(wrapped_len(&escapes, 10, hard), None);

    let folded = |row: usize| utf16(&format!("{}\x1b[39m", "a".repeat(2 * row)));
    assert_eq!(wrapped_len(&folded(32763), 32763, hard), Some(65532));
    assert_eq!(wrapped_len(&folded(32764), 32764, hard), None);
}

fn slice_len<T: Unit>(text: &[T], end: f64) -> Option<usize> {
    match slice_ansi::<T, T>(text, 0.0, end, &[], 0, false, SMALL_LIMIT) {
        Ok(Sliced::Text(units)) => Some(units.len()),
        Ok(_) => Some(text.len()),
        Err(OutOfMemory) => None,
    }
}

#[test]
fn the_list_of_waiting_sequences_is_bounded() {
    let around = |first: &str, sequence: &str, count, last: &str| {
        format!("{first}{}{last}", sequence.repeat(count))
    };
    let link = "\x1b]8;;http://example.com\x07";
    for (sequence, first, end) in [("\x1b[m", "a", 2.0), ("\x1b[m", "\u{3042}", 3.0)] {
        let text = |count| utf16(&around(first, sequence, count, "b"));
        assert_eq!(slice_len(&text(2730), end), Some(8192));
        assert_eq!(slice_len(&text(2731), end), None);
    }
    let lone_terminators = |count| {
        let mut text = b"a".to_vec();
        text.extend(std::iter::repeat_n(0x9C, count));
        text.push(b'b');
        text
    };
    assert_eq!(slice_len(&lone_terminators(2730), 2.0), Some(2732));
    assert_eq!(slice_len(&lone_terminators(2731), 2.0), None);

    let text = |count| around("a", link, count, "b").into_bytes();
    assert_eq!(slice_len(&text(2730), 2.0), Some(65528));
    assert_eq!(slice_len(&text(2731), 2.0), None);
    assert_eq!(
        slice_len(around("a", "\x1b[m", 2731, "").as_bytes(), 2.0),
        None
    );

    let runs = around("a", "\x1b[m", 2000, "").repeat(3);
    assert!(slice_len(runs.as_bytes(), 4.0).is_some());
    let before = around("a", "\x1b[m", 10000, "bcd");
    assert!(
        matches!(
            slice_ansi::<u8, u8>(before.as_bytes(), 2.0, 4.0, &[], 0, false, SMALL_LIMIT),
            Ok(Sliced::Text(_))
        ),
        "sequences before the range do not wait"
    );
}

fn sliced<I: Unit, O: Unit>(
    text: &[I],
    start: f64,
    end: f64,
    ellipsis: &[O],
    width: usize,
    ambiguous_as_wide: bool,
) -> String {
    let as_wide = |units: &[I]| {
        units
            .iter()
            .map(|unit| unit.value() as u16)
            .collect::<Vec<_>>()
    };
    let found = slice_ansi(text, start, end, ellipsis, width, ambiguous_as_wide, LIMIT).unwrap();
    decode(match found {
        Sliced::Unchanged => as_wide(text),
        Sliced::Ellipsis => ellipsis.iter().map(|unit| unit.value() as u16).collect(),
        Sliced::Text(units) => units.iter().map(|unit| unit.value() as u16).collect(),
    })
}

#[test]
fn slices() {
    for &(text, start, end, ellipsis, ambiguous_is_narrow, expected) in SLICED {
        let wide = !ambiguous_is_narrow;
        let mark = utf16(ellipsis);
        let width = utf16_width(&mark, false, wide);
        let found = sliced(&utf16(text), start, end, &mark, width, wide);
        assert_eq!(found, expected, "{text:?} {start} {end} {ellipsis:?}");
        if let Some(narrow) = latin1(text) {
            let found = match latin1(ellipsis) {
                Some(narrow_mark) => sliced(&narrow, start, end, &narrow_mark, width, wide),
                None => sliced(&narrow, start, end, &mark, width, wide),
            };
            assert_eq!(
                found, expected,
                "latin1 {text:?} {start} {end} {ellipsis:?}"
            );
        }
    }
}

#[test]
fn utf8_text() {
    assert_eq!(utf8_width(b""), 0);
    assert_eq!(utf8_width("a中b".as_bytes()), 4);
    assert_eq!(utf8_width(b"\x1b[31mab\x1b[0m\x1b]8;;u\x07c"), 3);
    assert_eq!(utf8_width("\u{9b}31mab\u{9d}0;t\u{9c}c".as_bytes()), 3);
    assert_eq!(utf8_width("§\u{a0}é".as_bytes()), 3);
    assert_eq!(utf8_width(b"\xff\xc3a\t\x7f"), 2);
    assert_eq!(utf8_width(&[b'x'; 100]), 100);

    assert_eq!(utf8_index_at_width(b"abc", 2), 2);
    assert_eq!(utf8_index_at_width(b"abc", 3), 3);
    assert_eq!(utf8_index_at_width("a中b".as_bytes(), 2), 1);
    assert_eq!(utf8_index_at_width("a中b".as_bytes(), 3), 4);
    assert_eq!(utf8_index_at_width(b"\x1b[31mab\x1b[0mcd", 2), 11);
    assert_eq!(utf8_index_at_width(b"ab\x1b[u nterminated", 2), 5);
    assert_eq!(utf8_index_at_width(b"ab\x1b[31;1", 2), 8);
}

#[test]
fn segments_between_escapes() {
    let segments = |text| AnsiIterator::init(text).collect::<Vec<_>>();
    assert_eq!(segments(b"plain"), [&b"plain"[..]]);
    assert_eq!(segments(b"\x1b[1ma\x1b[0mbc\x1b[2K"), [&b"a"[..], b"bc"]);
    assert_eq!(segments(b"\x1b[1m\x1b[0m"), [] as [&[u8]; 0]);
    assert_eq!(segments(b""), [] as [&[u8]; 0]);
}

#[test]
fn code_point_above_the_last_one() {
    assert_eq!(width::code_point_width(u32::MAX, false), 1);
}
