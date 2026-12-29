pub use bun_removable_features::{Feature, FeatureSet, TrimFeature};

#[derive(Clone, Default, Debug)]
pub struct TrimRequest {
    pub removes_unused: bool,
    pub allow: Vec<TrimFeature>,
    pub remove: Vec<TrimFeature>,
    pub remove_internal: Vec<Feature>,
    pub locales: Option<Vec<Box<[u8]>>>,
    pub logs: bool,
    /// The result is what other executables are built on: it keeps all that a program can ask for, and can be trimmed again.
    pub is_template: bool,
    /// The program loads no code from disk and builds none from text, so what it does not use may leave with it.
    pub sealed: bool,
    /// Act as with `sealed` if the build can prove that no code arrives which it has not seen.
    pub seals_if_proven: bool,
    /// What stays although the build does not see that the program uses it: the values of `--keep`.
    pub keep: Vec<Box<[u8]>>,
    /// A module that the program loads by a computed name is none of the runtime's own: `--only-named-modules`.
    pub only_named_modules: bool,
}

impl TrimRequest {
    pub fn is_enabled(&self) -> bool {
        self.removes_unused
            || !self.remove.is_empty()
            || !self.remove_internal.is_empty()
            || self.locales.is_some()
            || self.is_template
            || self.sealed
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn default_is_not_enabled() {
        assert!(!TrimRequest::default().is_enabled());
    }

    #[test]
    fn removes_unused_enables() {
        let request = TrimRequest {
            removes_unused: true,
            ..TrimRequest::default()
        };
        assert!(request.is_enabled());
    }

    #[test]
    fn remove_internal_enables() {
        let request = TrimRequest {
            remove_internal: vec![Feature::Jit],
            ..TrimRequest::default()
        };
        assert!(request.is_enabled());
    }

    #[test]
    fn template_enables() {
        let request = TrimRequest {
            is_template: true,
            ..TrimRequest::default()
        };
        assert!(request.is_enabled());
    }

    #[test]
    fn allow_alone_does_not_enable() {
        let request = TrimRequest {
            allow: vec![TrimFeature::ALL[0]],
            ..TrimRequest::default()
        };
        assert!(!request.is_enabled());
    }

    #[test]
    fn logs_alone_does_not_enable() {
        let request = TrimRequest {
            logs: true,
            ..TrimRequest::default()
        };
        assert!(!request.is_enabled());
    }

    #[test]
    fn locales_enable() {
        let request = TrimRequest {
            locales: Some(vec![Box::from(&b"de"[..])]),
            ..TrimRequest::default()
        };
        assert!(request.is_enabled());
    }
}
