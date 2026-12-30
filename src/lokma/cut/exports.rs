//! The tree of names in a Mach-O executable that a library finds functions by: `dlsym` walks it letter by letter.

use bun_core::strings;
use bun_sort::SharedSort as _;

use crate::Error;
use crate::tables::Stream;

const KIND: u64 = 3;
const ABSOLUTE: u64 = 2;
/// The name stands for one of another library, or has a function that finds the address.
const UNKNOWN: u64 = 8 | 16;
/// No name of a program is as long.
const NAME_LIMIT: usize = 1 << 16;

#[derive(Debug, Clone, PartialEq, Eq, PartialOrd, Ord)]
pub(crate) struct Export {
    pub(crate) name: Vec<u8>,
    flags: u64,
    /// From the header of the executable on.
    pub(crate) address: u64,
}

impl Export {
    #[cfg(test)]
    pub(crate) fn new(name: &[u8], address: u64) -> Self {
        Self {
            name: name.to_vec(),
            flags: 0,
            address,
        }
    }

    /// Whether it stands for a place, and not for a number.
    pub(crate) fn has_address(&self) -> bool {
        self.flags & KIND != ABSOLUTE
    }
}

/// The names in the order of their letters.
pub(crate) fn read_exports(tree: &[u8]) -> Result<Vec<Export>, Error> {
    let mut exports = Vec::new();
    let mut open = if tree.is_empty() { Vec::new() } else { vec![(0, Vec::new())] };
    let mut visits = 0;
    while let Some((at, name)) = open.pop() {
        visits += 1;
        if visits > tree.len() || name.len() > NAME_LIMIT {
            return Err(Error::Damaged("the tree of names has no end"));
        }
        let mut node = Stream(tree.get(at..).ok_or(Error::NotAnExecutable)?);
        let size = node.length()?;
        let mut own = Stream(node.take(size)?);
        if size > 0 {
            let flags = own.number()?;
            if flags & UNKNOWN != 0 {
                return Err(Error::Damaged("a name stands for one of another library"));
            }
            exports.push(Export {
                name: name.clone(),
                flags,
                address: own.number()?,
            });
        }
        for _ in 0..node.take(1)?[0] {
            let length = strings::index_of_char_usize(node.0, 0).ok_or(Error::NotAnExecutable)?;
            let letters = node.take(length + 1)?;
            open.push((node.length()?, [&name, &letters[..length]].concat()));
        }
    }
    exports.shared_sort_unstable();
    Ok(exports)
}

struct Node {
    own: Vec<u8>,
    children: Vec<(Vec<u8>, usize)>,
    offset: usize,
}

fn number(mut value: u64, out: &mut Vec<u8>) {
    while value > 0x7F {
        out.push(value as u8 | 0x80);
        value >>= 7;
    }
    out.push(value as u8);
}

/// The tree for `exports`, which stand in the order of their letters.
pub(crate) fn write_exports(exports: &[Export]) -> Vec<u8> {
    if exports.is_empty() {
        return Vec::new();
    }
    let mut nodes = Vec::new();
    add_node(exports, 0, &mut nodes);
    loop {
        let mut end = 0;
        let mut is_settled = true;
        for index in 0..nodes.len() {
            is_settled &= nodes[index].offset == end;
            nodes[index].offset = end;
            end += bytes_of(&nodes, index).len();
        }
        if is_settled {
            return (0..nodes.len()).flat_map(|index| bytes_of(&nodes, index)).collect();
        }
    }
}

/// Adds the node for all of `exports`, which have their first `depth` letters in common, and gives its number.
fn add_node(exports: &[Export], depth: usize, nodes: &mut Vec<Node>) -> usize {
    let index = nodes.len();
    let mut own = Vec::new();
    let mut rest = exports;
    if let Some((export, others)) = exports.split_first()
        && export.name.len() == depth
    {
        number(export.flags, &mut own);
        number(export.address, &mut own);
        rest = others;
    }
    nodes.push(Node {
        own,
        children: Vec::new(),
        offset: 0,
    });
    while let Some(first) = rest.first() {
        let count = rest.partition_point(|export| export.name[depth] <= first.name[depth]);
        let last = &rest[count - 1].name;
        let common = first.name[depth..].iter().zip(&last[depth..]).take_while(|(a, b)| a == b).count();
        let child = add_node(&rest[..count], depth + common, nodes);
        nodes[index].children.push((first.name[depth..depth + common].to_vec(), child));
        rest = &rest[count..];
    }
    index
}

fn bytes_of(nodes: &[Node], index: usize) -> Vec<u8> {
    let node = &nodes[index];
    let mut bytes = Vec::new();
    number(node.own.len() as u64, &mut bytes);
    bytes.extend_from_slice(&node.own);
    bytes.push(node.children.len() as u8);
    for (letters, child) in &node.children {
        bytes.extend_from_slice(letters);
        bytes.push(0);
        number(nodes[*child].offset as u64, &mut bytes);
    }
    bytes
}

#[cfg(test)]
mod tests {
    use super::*;

    fn exports(names: &[&str]) -> Vec<Export> {
        let mut exports: Vec<_> = names
            .iter()
            .enumerate()
            .map(|(index, name)| Export {
                name: name.as_bytes().to_vec(),
                flags: index as u64 % 3,
                address: 0x37 * index as u64 * index as u64,
            })
            .collect();
        exports.sort_unstable();
        exports
    }

    #[test]
    fn every_name_comes_back() {
        let many: Vec<String> = (0..2000).map(|index| format!("_napi_{:x}_{index}", index * 7919 % 4093)).collect();
        let many: Vec<&str> = many.iter().map(String::as_str).collect();
        for names in [
            &[][..],
            &["_main"],
            &["_a", "_ab", "_abc", "_b"],
            &["__mh_execute_header", "_plus", "__Znwm", "__ZnwmSt11align_val_t"],
            &many,
        ] {
            let exports = exports(names);
            assert_eq!(read_exports(&write_exports(&exports)), Ok(exports));
        }
    }

    #[test]
    fn a_damaged_tree_gives_a_result_or_an_error() {
        let tree = write_exports(&exports(&["_a", "_ab", "_abc", "_b", "_napi_call"]));
        for at in 0..tree.len() {
            for byte in [0, 1, 0x7F, 0x80, 0xFF] {
                let mut damaged = tree.clone();
                damaged[at] = byte;
                let _ = read_exports(&damaged);
            }
            let _ = read_exports(&tree[..at]);
        }
        let loops = [0, 1, b'a', 0, 0];
        assert!(read_exports(&loops).is_err());
    }
}
