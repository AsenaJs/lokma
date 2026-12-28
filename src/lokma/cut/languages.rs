//! The words for languages: `locale:de` for a language that the program names, `locale:*` where it can ask for any, and
//! `locale:any` beside either, which keeps what every language needs (`scripts/build/lokma/cut-rules.ts`).

use bun_core::strings;

pub(crate) const PREFIX: &[u8] = b"locale:";
pub(crate) const EVERY: &[u8] = b"locale:*";
pub(crate) const ANY: &[u8] = b"locale:any";
/// English with what the tables of `bun_intl` do not have.
pub(crate) const ENGLISH: &[u8] = b"locale:en";

/// What a tag says instead of the language that it names: CLDR's aliases of languages that ICU's data have.
const ALIASES: &str = concat!(
    "adp=dz afr=af aka=ak alb=sq als=sq amh=am ara=ar arb=ar arm=hy asm=as aze=az azj=az bak=ba bam=bm baq=eu ",
    "bel=be ben=bn bh=bho bih=bho bod=bo bos=bs bre=br bul=bg bur=my bxk=luy bxr=bua cat=ca ces=cs che=ce ",
    "chi=zh chv=cv cld=syr cls=sa cmn=zh cnr=sr cor=kw cym=cy cze=cs dan=da deu=de dgo=doi drh=mn drw=fa ",
    "dut=nl dzo=dz ekk=et ell=el eng=en epo=eo est=et eus=eu ewe=ee fao=fo fas=fa fin=fi fra=fr fre=fr fry=fy ",
    "fuc=ff ful=ff gaz=om geo=ka ger=de gla=gd gle=ga glg=gl glv=gv gom=kok gre=el guj=gu hau=ha hbs=sr ",
    "heb=he hin=hi hrv=hr hun=hu hye=hy ibo=ig ice=is iii=ii ile=ie in=id ina=ia ind=id isl=is ita=it iw=he ",
    "jav=jv ji=yi jpn=ja jw=jv kal=kl kan=kn kas=ks kat=ka kaz=kk khk=mn khm=km kik=ki kin=rw kir=ky kmr=ku ",
    "kor=ko kur=ku lao=lo lav=lv lin=ln lit=lt ltz=lb lub=lu lug=lg lvs=lv mac=mk mal=ml mao=mi mar=mr may=ms ",
    "mkd=mk mlg=mg mlt=mt mo=ro mol=ro mon=mn mri=mi msa=ms mup=raj mya=my nde=nd nep=ne nld=nl nno=nn nob=nb ",
    "nor=no npi=ne oci=oc ori=or orm=om ory=or oss=os pan=pa pbu=ps per=fa pes=fa plt=mg pol=pl por=pt prp=gu ",
    "prs=fa pus=ps que=qu quz=qu roh=rm ron=ro rum=ro run=rn rus=ru sag=sg san=sa scc=sr scr=hr sh=sr sin=si ",
    "slk=sk slo=sk slv=sl sme=se sna=sn snd=sd som=so sot=st spa=es spy=kln sqi=sq src=sc srd=sc srp=sr ",
    "sun=su swa=sw swc=sw swe=sv swh=sw tam=ta tat=tt tel=te tgk=tg tgl=fil tha=th tib=bo tir=ti tl=fil ",
    "tnf=fa ton=to tsn=tn tuk=tk tur=tr tw=ak twi=ak uig=ug ukr=uk urd=ur uzb=uz uzn=uz vie=vi wel=cy wol=wo ",
    "xho=xh ydd=yi yid=yi yor=yo zha=za zho=zh zsm=ms zul=zu zyb=za ",
);

/// The languages whose data a language takes as well. ICU looks for Bokmål and Nynorsk in Norwegian, for Hindi in Latin
/// letters in English, and for the order of letters of Cantonese and Najdi Arabic in Chinese and Arabic.
const BRINGS: [(&str, &[&str]); 6] = [
    ("ars", &["ar"]),
    ("hi", &["en"]),
    ("nb", &["nn", "no"]),
    ("nn", &["nb", "no"]),
    ("no", &["nb", "nn"]),
    ("yue", &["zh"]),
];

/// The functions of ECMA-402 that take a language, and what all others hang on.
pub(crate) const FUNCTIONS: [&[u8]; 5] = [
    b"toLocaleString",
    b"toLocaleDateString",
    b"toLocaleTimeString",
    b"localeCompare",
    b"Intl",
];

/// Options and methods that need the data of ICU in English as well.
pub(crate) const ENGLISH_NEEDS_ICU: [&[u8]; 6] = [
    b"calendar",
    b"numberingSystem",
    b"roundingIncrement",
    b"shortGeneric",
    b"longGeneric",
    b"getTimeZones",
];

/// The names that decide which parts of a language stay, for a program that holds `Intl` as a whole. `Segmenter` is the
/// last: its dictionaries are shared by all languages.
pub(crate) const PARTS: [&[u8]; 12] = [
    b"localeCompare",
    b"toLocaleString",
    b"Collator",
    b"DateTimeFormat",
    b"NumberFormat",
    b"DisplayNames",
    b"DurationFormat",
    b"RelativeTimeFormat",
    b"PluralRules",
    b"timeZoneName",
    b"timeStyle",
    b"Segmenter",
];

/// The language of a tag in lower case, and the rest behind it. `None` if it begins with nothing that can be one.
fn divide(tag: &[u8]) -> Option<(String, &[u8])> {
    let (language, rest) = strings::split_once_char(tag, b'-').unwrap_or((tag, b""));
    let is_language = matches!(language.len(), 2 | 3 | 5..=8) && language.iter().all(u8::is_ascii_alphabetic);
    let language = core::str::from_utf8(language).ok().filter(|_| is_language)?;
    Some((language.to_ascii_lowercase(), rest))
}

fn alias_of(language: &str) -> Option<&'static str> {
    let pairs = ALIASES.split_ascii_whitespace();
    pairs.filter_map(|pair| pair.strip_prefix(language)?.strip_prefix('=')).next()
}

/// The word of the language that a tag begins with, of the one that it stands for, and of those that come with it.
pub(crate) fn words_of_language(tag: &[u8]) -> Vec<Vec<u8>> {
    let Some((written, _)) = divide(tag) else {
        return Vec::new();
    };
    let meant = alias_of(&written).unwrap_or(&written);
    let brought = BRINGS.iter().filter(|(language, _)| *language == meant);
    let brought = brought.flat_map(|(_, others)| others.iter().copied());
    let mut languages: Vec<&str> = [meant, &written].into_iter().chain(brought).collect();
    languages.dedup();
    let words = languages.into_iter();
    words.map(|language| [PREFIX, language.as_bytes()].concat()).collect()
}

/// The languages whose data a tag needs, each as its code with zeros behind it. `--trim-locales` takes `de_AT` like `de-AT`.
pub fn codes_of_tag(tag: &[u8]) -> Vec<[u8; 4]> {
    let words = words_of_language(strings::split_any(tag, b"-_").next().unwrap_or(tag));
    let codes = words.iter().filter_map(|word| word.strip_prefix(PREFIX));
    let padded = codes.filter_map(|code| {
        let mut padded = [0; 4];
        padded.get_mut(..code.len())?.copy_from_slice(code);
        Some(padded)
    });
    padded.collect()
}

/// What a program needs for a tag that it names. `en` and `en-US` alone need nothing of ICU.
pub(crate) fn words_of_tag(tag: &[u8]) -> Vec<Vec<u8>> {
    let is_english = divide(tag).is_some_and(|(language, rest)| {
        alias_of(&language).unwrap_or(&language) == "en" && (rest.is_empty() || rest.eq_ignore_ascii_case(b"US"))
    });
    if is_english { Vec::new() } else { words_of_language(tag) }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_tag_has_the_code_of_its_language() {
        for tag in ["de", "de-AT", "de_AT", "DE", "deu"] {
            assert!(codes_of_tag(tag.as_bytes()).contains(b"de\0\0"), "{tag}");
        }
        for tag in ["", "d", "_de", "1de"] {
            assert!(codes_of_tag(tag.as_bytes()).is_empty(), "{tag}");
        }
    }
}
