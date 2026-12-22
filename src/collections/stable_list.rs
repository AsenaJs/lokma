use std::cell::{Cell, OnceCell};

const FIRST_CHUNK: u32 = 16;
const CHUNKS: usize = 29;

/// A list for one thread that grows through a shared reference. An element never moves, so a reference to one stays valid
/// while others are added. Each chunk is twice as long as the one before it.
pub struct StableList<T> {
    chunks: [OnceCell<Box<[OnceCell<T>]>>; CHUNKS],
    len: Cell<u32>,
}

/// The chunk of an element, and its place in there.
fn place_of(index: u32) -> (usize, usize) {
    let shifted = u64::from(index) + u64::from(FIRST_CHUNK);
    let chunk = shifted.ilog2() - FIRST_CHUNK.ilog2();
    let start = u64::from(FIRST_CHUNK) << chunk;
    (chunk as usize, (shifted - start) as usize)
}

impl<T> Default for StableList<T> {
    fn default() -> Self {
        Self::new()
    }
}

impl<T> StableList<T> {
    pub const fn new() -> Self {
        Self {
            chunks: [const { OnceCell::new() }; CHUNKS],
            len: Cell::new(0),
        }
    }

    pub fn len(&self) -> u32 {
        self.len.get()
    }

    pub fn is_empty(&self) -> bool {
        self.len() == 0
    }

    /// Returns the index of the element.
    pub fn push(&self, element: T) -> u32 {
        let index = self.len.get();
        let (chunk, place) = place_of(index);
        let places = self.chunks[chunk].get_or_init(|| {
            let length = (FIRST_CHUNK as usize) << chunk;
            (0..length).map(|_| OnceCell::new()).collect()
        });
        let is_free = places[place].set(element).is_ok();
        debug_assert!(is_free);
        self.len.set(index + 1);
        index
    }

    /// Panics if there is no such element.
    pub fn get(&self, index: u32) -> &T {
        let (chunk, place) = place_of(index);
        self.chunks[chunk]
            .get()
            .and_then(|places| places[place].get())
            .expect("an index below the length")
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn elements_keep_their_places() {
        let list = StableList::new();
        assert!(list.is_empty());
        assert_eq!(list.push(0u32), 0);
        let first: *const u32 = list.get(0);
        for number in 1..5000 {
            assert_eq!(list.push(number), number);
        }
        assert_eq!(list.len(), 5000);
        assert!((0..5000).all(|number| *list.get(number) == number));
        assert!(core::ptr::eq(first, list.get(0)));
    }

    #[test]
    fn chunks_follow_each_other() {
        assert_eq!(place_of(0), (0, 0));
        assert_eq!(place_of(15), (0, 15));
        assert_eq!(place_of(16), (1, 0));
        assert_eq!(place_of(47), (1, 31));
        assert_eq!(place_of(48), (2, 0));
        assert_eq!(place_of(u32::MAX).0, 28);
    }

    #[test]
    #[should_panic(expected = "an index below the length")]
    fn an_element_that_is_missing_panics() {
        StableList::<u8>::new().get(3);
    }
}
