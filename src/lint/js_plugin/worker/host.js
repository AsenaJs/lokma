// ------------- the host -------------

{
  const ObjectCreate = Object.create;
  const defineProperty = Object.defineProperty;
  const getOwnPropertyDescriptor = Object.getOwnPropertyDescriptor;
  const freeze = Object.freeze;
  const preventExtensions = Object.preventExtensions;
  const hasOwn = Object.hasOwn;
  const isArray = Array.isArray;
  const ArrayOf = Array;
  const MapOf = Map;
  const WeakMapOf = WeakMap;
  const WeakSetOf = WeakSet;
  const StringOf = String;
  const NumberOf = Number;
  const call = Function.prototype.call;
  const mapGet = call.bind(Map.prototype.get);
  const mapSet = call.bind(Map.prototype.set);
  const mapHas = call.bind(Map.prototype.has);
  const mapSize = call.bind(getOwnPropertyDescriptor(Map.prototype, "size").get);
  const weakGet = call.bind(WeakMap.prototype.get);
  const weakSet = call.bind(WeakMap.prototype.set);
  const weakAdd = call.bind(WeakSet.prototype.add);
  const weakHas = call.bind(WeakSet.prototype.has);
  const encoder = new TextEncoder();

  const { ask, lazy } = native;

  const notExpected = what => new TypeError(`The ${what} are not as expected`);

  // ------------- the file -------------

  let fileText = "";
  let fileFlags = 0;
  let isLinting = false;
  let lineStarts = null;
  let lastLine = 1;

  const wantsFixes = () => (fileFlags & 1) !== 0;
  const hasBOM = () => (fileFlags & 2) !== 0;
  const isEspree = () => (fileFlags & 4) !== 0;
  const isOxlint = () => (fileFlags & 16) !== 0;
  const shortensNodes = () => (fileFlags & 256) !== 0;
  const hasTypes = () => (fileFlags & 512) !== 0;
  const isBeforeESLint10 = () => (fileFlags & 1024) !== 0;
  const hasStartEnd = () => (fileFlags & 2048) !== 0;

  function findLineStarts() {
    const starts = [0];
    let count = 1;
    const length = fileText.length;
    for (let i = 0; i < length; ++i) {
      const character = fileText.charCodeAt(i);
      if (character === 13) {
        if (i + 1 < length && fileText.charCodeAt(i + 1) === 10) ++i;
      } else if (character !== 10 && (character | 1) !== 0x2029) continue;
      starts[count++] = i + 1;
    }
    lastLine = 1;
    return starts;
  }

  const linesStarts = () => (lineStarts ??= findLineStarts());

  let positionLine = 0;
  let positionColumn = 0;

  function findPosition(index) {
    const starts = linesStarts();
    let line = lastLine;
    if (!(starts[line - 1] <= index && (line === starts.length || index < starts[line]))) {
      let low = 0;
      let high = starts.length;
      while (low < high) {
        const middle = (low + high) >> 1;
        if (index < starts[middle]) high = middle;
        else low = middle + 1;
      }
      line = low;
      if (line === 0) {
        positionLine = 0;
        positionColumn = NaN;
        return;
      }
      lastLine = line;
    }
    positionLine = line;
    positionColumn = index - starts[line - 1];
  }

  function createPosition(index) {
    findPosition(index);
    return { line: positionLine, column: positionColumn };
  }

  // ------------- classes of parsers -------------

  function Position(line, column) {
    if (!new.target) throw new TypeError("Illegal constructor");
    return acornPosition(line, column);
  }
  function acornPosition(line, column) {
    const position = ObjectCreate(Position.prototype);
    position.line = line;
    position.column = column;
    return position;
  }
  defineProperty(Position.prototype, "offset", {
    value: {
      offset(count) {
        const { line, column } = this;
        return acornPosition(line, NumberOf(column) + NumberOf(count));
      },
    }.offset,
    writable: true,
    configurable: true,
  });
  function SourceLocation(parser, start, end) {
    throw new TypeError("Illegal constructor");
  }
  function Node(parser, position, location) {
    throw new TypeError("Illegal constructor");
  }
  const acornToken = function Token(parser) {
    throw new TypeError("Illegal constructor");
  };
  const oxlintTokenClass = function Token() {
    throw new TypeError("Illegal constructor");
  };
  const oxlintCommentClass = function Comment() {
    throw new TypeError("Illegal constructor");
  };

  const ESPREE_TOKEN_LOC = 0;
  const ESPREE_OTHER_LOC = 1;
  const TYPESCRIPT_LOC = 2;
  const OXLINT_LOC = 3;

  function createLoc(kind, start, end) {
    findPosition(start);
    const startLine = positionLine;
    const startColumn = positionColumn;
    findPosition(end);
    const endLine = positionLine;
    const endColumn = positionColumn;
    if (kind === TYPESCRIPT_LOC) {
      return { end: { column: endColumn, line: endLine }, start: { column: startColumn, line: startLine } };
    }
    if (kind === OXLINT_LOC) {
      return { start: { line: startLine, column: startColumn }, end: { line: endLine, column: endColumn } };
    }
    const loc = kind === ESPREE_TOKEN_LOC ? ObjectCreate(SourceLocation.prototype) : {};
    loc.start = acornPosition(startLine, startColumn);
    loc.end = acornPosition(endLine, endColumn);
    return loc;
  }

  function createLocOf(nodeOrToken) {
    const range = nodeOrToken.range;
    const start = NumberOf(range[0]);
    const end = NumberOf(range[1]);
    const kind = isOxlint() ? OXLINT_LOC : isEspree() ? ESPREE_TOKEN_LOC : TYPESCRIPT_LOC;
    return createLoc(kind, start, end);
  }

  function computeLoc(nodeOrToken) {
    const loc = createLocOf(nodeOrToken);
    const oxlint = isOxlint();
    defineProperty(nodeOrToken, "loc", { value: loc, writable: true, enumerable: !oxlint, configurable: !oxlint });
    return loc;
  }

  const locGetter = getOwnPropertyDescriptor(
    {
      get loc() {
        return computeLoc(this);
      },
    },
    "loc",
  ).get;

  // ------------- nodes -------------

  const TYPESCRIPT = 0;
  const ESPREE = 1;
  const OXLINT = 2;
  const OXLINT_JAVASCRIPT = 3;
  const TYPESCRIPT_WITH_START_END = 4;

  const WHAT_TYPE = 0xf0;
  const WHAT_START = 0xf1;
  const WHAT_END = 0xf2;
  const WHAT_RANGE = 0xf3;
  const WHAT_PARENT = 0xf4;
  const WHAT_LOC = 0xf5;
  const WHAT_UNDEFINED = 0xf6;
  const WHAT_COMMENTS = 0xf7;
  const WHAT_TOKENS = 0xf8;
  const WHAT_DEPRECATED = 0xf9;
  const WHAT_FALSE = 0xfa;
  const WHAT_EMPTY_LIST = 0xfb;
  const WHAT_VALUE = 0xfc;

  const KEYS_OF_OTHER_TYPES = [["argument"], [], ["expression"], ["typeAnnotation"], ["name", "arguments"]];

  let layoutData = null;
  let deprecated = null;
  const madeVisitorKeys = [];
  const nodePrototypes = [];

  const layoutKind = () => {
    if (isOxlint()) return shortensNodes() ? OXLINT_JAVASCRIPT : OXLINT;
    if (isEspree()) return ESPREE;
    return hasStartEnd() ? TYPESCRIPT_WITH_START_END : TYPESCRIPT;
  };
  const isTypeScriptKind = kind => kind === TYPESCRIPT || kind === TYPESCRIPT_WITH_START_END;
  const isOxlintKind = kind => kind === OXLINT || kind === OXLINT_JAVASCRIPT;

  function latin1(bytes, start, end) {
    let result = "";
    for (let i = start; i < end; ++i) result += StringOf.fromCharCode(bytes[i]);
    return result;
  }

  function loadLayouts() {
    const buffer = ask(15);
    if (buffer === null || buffer.byteLength < 20) throw notExpected("layouts");
    const words = new Uint32Array(buffer, 0, buffer.byteLength >>> 2);
    const typeCount = words[0];
    const stringCount = words[1];
    const wordCount = words[2];
    const orderLength = words[4];
    if (words[3] !== 5) throw notExpected("layouts");
    const bytes = new Uint8Array(buffer, wordCount * 4);
    const names = new MapOf();
    const name = reference => {
      let known = mapGet(names, reference);
      if (known === undefined) {
        const start = reference >>> 8;
        mapSet(names, reference, (known = latin1(bytes, start, start + (reference & 255))));
      }
      return known;
    };
    let at = 5;
    const typeNames = [];
    const layouts = [[], [], [], [], []];
    for (let type = 0; type < typeCount; ++type) {
      typeNames[type] = name(words[at++]);
      for (let kind = 0; kind < 5; ++kind) {
        const fieldCount = words[at];
        const visitorKeys = words[at + 1];
        const leftOut = words[at + 2];
        const lengths = [words[at + 3], words[at + 4]];
        at += 5;
        const orders = [null, null];
        for (let order = 0; order < 2; ++order) {
          const length = lengths[order];
          if (length === 0) continue;
          const properties = [];
          for (let i = 0; i < length; ++i) {
            properties[i] = { key: name(words[at]), what: words[at + 1] };
            at += 2;
          }
          orders[order] = properties;
        }
        layouts[kind][type] = {
          fieldCount,
          visitorKeys,
          leftOut,
          properties: orders[0],
          alternate: orders[1],
          templates: [],
        };
      }
    }
    const strings = [];
    for (let i = 0; i < stringCount; ++i) strings[i] = name(words[at++]);
    const orders = [];
    for (let i = 0; i < 3; ++i) {
      const count = words[at++];
      const order = [];
      for (let j = 0; j < count; ++j) {
        order[j] = { name: name(words[at]), type: words[at + 1] };
        at += 2;
      }
      orders[i] = order;
    }
    if (at - orderLength - stringCount > wordCount) throw notExpected("layouts");
    return { typeNames, layouts, strings, orders };
  }

  function prototypeOfNodes(kind) {
    if (isTypeScriptKind(kind)) return Object.prototype;
    const slot = kind === ESPREE ? ESPREE : OXLINT;
    let prototype = nodePrototypes[slot];
    if (prototype !== undefined) return prototype;
    if (kind === ESPREE) prototype = Node.prototype;
    else {
      prototype = {};
      defineProperty(prototype, "loc", { get: locGetter, enumerable: true });
    }
    nodePrototypes[slot] = prototype;
    return prototype;
  }

  function templateFor(kind, layout, which, isAlternate) {
    const index = which * 2 + (isAlternate ? 1 : 0);
    let template = layout.templates[index];
    if (template !== undefined) return template;
    const properties = isAlternate ? layout.alternate : layout.properties;
    const has = what => {
      if (what >= WHAT_TYPE || !((layout.leftOut >>> what) & 1)) return true;
      let below = layout.leftOut & ((1 << what) - 1);
      let bit = 0;
      for (; below !== 0; below &= below - 1) ++bit;
      return ((which >>> bit) & 1) !== 0;
    };
    const plan = [];
    let count = 0;
    for (let i = 0; i < properties.length; ++i) {
      if (has(properties[i].what)) plan[count++] = properties[i];
    }
    template = { plan, prototype: prototypeOfNodes(kind) };
    layout.templates[index] = template;
    return template;
  }

  let tree = null;

  function emptyOfLength(length) {
    const array = new ArrayOf(length);
    for (let i = 0; i < length; ++i) array[i] = undefined;
    return array;
  }

  function makeNodes(buffer, offset, byteLength) {
    const bad = () => new TypeError("The tree is not as expected");
    if (layoutData === null || byteLength < 32 || offset % 8 !== 0) throw bad();
    const header = new Uint32Array(buffer, offset, 8);
    const count = header[0];
    const fieldCount = header[1];
    const listCount = header[2];
    const stringCount = header[3];
    const numberCount = header[4];
    const extraLength = header[5];
    const alternateCount = header[6];
    let at = offset + 32;
    const numbers = new Float64Array(buffer, at, numberCount);
    at += numberCount * 8;
    const part = length => {
      const words = new Uint32Array(buffer, at, length);
      at += length * 4;
      return words;
    };
    const starts = part(count);
    const ends = part(count);
    const parents = part(count);
    const fields = part(fieldCount);
    const lists = part(listCount);
    const strings = part(stringCount);
    const alternates = part(alternateCount);
    const types = new Uint8Array(buffer, at, count);
    const extra = new Uint8Array(buffer, at + count, extraLength);

    const kind = layoutKind();
    const layouts = layoutData.layouts[kind];
    const { typeNames, strings: known } = layoutData;
    const text = fileText;
    const textLength = text.length;
    const oxlint = isOxlintKind(kind);
    const typescript = isTypeScriptKind(kind);
    const absent = isOxlint() ? null : undefined;
    let extraText = null;

    const offsets = new Uint32Array(count);
    let total = 0;
    for (let id = 0; id < count; ++id) {
      const type = types[id];
      if (type >= typeNames.length || parents[id] >= count) throw bad();
      offsets[id] = total;
      total += layouts[type].fieldCount;
    }
    if (total > fields.length) throw bad();

    const nodes = emptyOfLength(count);

    const slice = (start, end) => {
      if (end > textLength) end = textLength;
      if (start > end) start = end;
      return text.slice(start, end);
    };
    const value = (word, start, end) => {
      const number = word >>> 4;
      switch (word & 15) {
        case 0:
          switch (number) {
            case 0:
              return absent;
            case 1:
              return null;
            case 2:
              return false;
            case 3:
              return true;
            case 4:
              return slice(start, end);
            default:
              return slice(start + 1, end ? end - 1 : 0);
          }
        case 1:
          if (number >= count) throw bad();
          return nodes[number];
        case 2:
          return list(number);
        case 3: {
          const from = strings[2 * number];
          const to = strings[2 * number + 1];
          if (from < 0x80000000) return slice(from, to);
          extraText ??= decodeUtf8(extra);
          return extraText.slice(from - 0x80000000, to);
        }
        case 4:
          return known[number];
        case 5:
          return number;
        case 6:
          return numbers[number];
        case 7: {
          const length = lists[number];
          let result = "";
          for (let i = 1; i <= length; ++i) result += StringOf.fromCharCode(lists[number + i]);
          return result;
        }
        default:
          return made(word & 15, number, start, end);
      }
    };
    const made = (tag, position, start, end) => {
      const isBigInt = tag > 10;
      const first = value(lists[position], start, end);
      const second = isBigInt ? undefined : value(lists[position + 1], start, end);
      if (tag === 9 || tag === 10) {
        const secondIsFirst = tag === 9 ? typescript : !typescript;
        if (tag === 9) return secondIsFirst ? { flags: second, pattern: first } : { pattern: first, flags: second };
        return secondIsFirst ? { raw: second, cooked: first } : { cooked: first, raw: second };
      }
      if (isBigInt) return BigInt(first);
      try {
        return new RegExp(first, second);
      } catch {
        return null;
      }
    };
    const list = position => {
      const length = lists[position];
      const result = new ArrayOf(length);
      for (let i = 0; i < length; ++i) {
        const id = lists[position + 1 + i];
        result[i] = id ? nodes[id] : null;
      }
      return result;
    };

    let alternatesLeft = alternates.length;
    for (let id = count; id-- > 0; ) {
      const type = types[id];
      const layout = layouts[type];
      const first = offsets[id];
      const start = starts[id];
      const end = ends[id];
      let which = 0;
      if (layout.leftOut !== 0) {
        let bit = 0;
        for (let i = 0; i < layout.fieldCount; ++i) {
          if ((layout.leftOut >>> i) & 1) which |= (fields[first + i] ? 1 : 0) << bit++;
        }
      }
      let isAlternate = alternatesLeft !== 0 && alternates[alternatesLeft - 1] === id;
      if (isAlternate) --alternatesLeft;
      isAlternate &&= layout.alternate !== null;
      const template = templateFor(kind, layout, which, isAlternate);
      const { plan } = template;
      const node = typescript ? {} : ObjectCreate(template.prototype);
      nodes[id] = node;
      for (let i = 0; i < plan.length; ++i) {
        const { key, what } = plan[i];
        if (what < WHAT_TYPE) {
          node[key] = value(fields[first + what], start, end);
          continue;
        }
        switch (what) {
          case WHAT_TYPE:
            node[key] = typeNames[type];
            break;
          case WHAT_START:
            node[key] = start;
            break;
          case WHAT_END:
            node[key] = end;
            break;
          case WHAT_RANGE:
            node[key] = [start, end];
            break;
          case WHAT_PARENT:
            node[key] = null;
            break;
          case WHAT_LOC:
          case WHAT_COMMENTS:
          case WHAT_TOKENS:
            if (what !== WHAT_LOC && oxlint) {
              defineProperty(node, key, {
                get: key === "tokens" ? programTokensGetter : programCommentsGetter,
                enumerable: true,
                configurable: true,
              });
            } else lazy(node, key);
            break;
          case WHAT_DEPRECATED: {
            const pair = deprecated[`${typeNames[type]}.${key}`];
            defineProperty(node, key, { get: pair[0], set: pair[1], configurable: true });
            break;
          }
          case WHAT_EMPTY_LIST:
            node[key] = [];
            break;
          case WHAT_FALSE:
            node[key] = false;
            break;
          case WHAT_VALUE:
            node[key] = "value";
            break;
          default:
            node[key] = oxlint ? null : undefined;
        }
      }
    }
    for (let id = 1; id < count; ++id) nodes[id].parent = nodes[parents[id]];
    tree = { nodes, starts, ends, parents, lastDescendants: null };
    return nodes;
  }

  function decodeUtf8(bytes) {
    return new TextDecoder("utf-8", { ignoreBOM: true }).decode(bytes);
  }

  function visitorKeysOf(kind) {
    if (kind === OXLINT_JAVASCRIPT) kind = OXLINT;
    else if (kind === TYPESCRIPT_WITH_START_END) kind = TYPESCRIPT;
    let all = madeVisitorKeys[kind];
    if (all !== undefined) return all;
    all = {};
    const { orders, layouts, typeNames } = layoutData;
    const order = orders[kind];
    for (let i = 0; i < order.length; ++i) {
      const { name, type } = order[i];
      const keys = [];
      let count = 0;
      if (type >= typeNames.length) {
        const other = KEYS_OF_OTHER_TYPES[0xffffffff - type];
        for (let j = 0; j < other.length; ++j) keys[count++] = other[j];
      } else {
        const layout = layouts[kind === ESPREE ? ESPREE : TYPESCRIPT][type];
        for (let field = 0; field < layout.fieldCount; ++field) {
          if (!((layout.visitorKeys >>> field) & 1)) continue;
          const { properties } = layout;
          for (let j = 0; j < properties.length; ++j) {
            if (properties[j].what === field) keys[count++] = properties[j].key;
          }
        }
      }
      all[name] = freeze(keys);
    }
    return (madeVisitorKeys[kind] = freeze(all));
  }

  // ------------- code paths -------------

  function shape(prototype, keys, first, hidden) {
    if (prototype === null || typeof prototype !== "object" || !isArray(keys) || keys.length === 0) {
      throw new TypeError("Expected a prototype and keys");
    }
    const count = keys.length;
    hidden = typeof hidden === "number" ? Math.min(hidden >>> 0, count) : 0;
    const template = ObjectCreate(prototype);
    for (let i = 0; i < count; ++i) {
      const isHidden = i >= count - hidden;
      defineProperty(template, keys[i], {
        value: i === 0 ? first : undefined,
        writable: !isHidden,
        enumerable: !isHidden,
        configurable: !isHidden,
      });
    }
    weakSet(shapes, template, { prototype, hidden });
    return template;
  }
  const shapes = new WeakMapOf();

  function codePaths(templates, origins) {
    const bad = () => new TypeError("The code paths are not as expected");
    if (!isArray(templates) || !isArray(origins) || !isLinting) throw bad();
    const buffer = ask(11);
    if (buffer === null || buffer.byteLength < 16) throw bad();
    const words = new Uint32Array(buffer, 0, buffer.byteLength >>> 2);
    const eventCount = words[0];
    const pathCount = words[1];
    const segmentCount = words[2];
    const pathsAt = 4 + eventCount * 4;
    const segmentsAt = pathsAt + pathCount * 7;
    const listsAt = segmentsAt + segmentCount * 8;
    if (listsAt + words[3] > words.length) throw bad();
    const pathPrototype = weakGet(shapes, templates[0]).prototype;
    const segmentPrototype = weakGet(shapes, templates[2]).prototype;
    const events = words.slice(4, pathsAt);
    const paths = emptyOfLength(pathCount);
    const segments = emptyOfLength(segmentCount);
    for (let i = 0; i < pathCount; ++i) paths[i] = ObjectCreate(pathPrototype);
    const isUsed = i => (words[segmentsAt + i * 8 + 2] & 2) !== 0;
    for (let i = 0; i < segmentCount; ++i) {
      if (isUsed(i)) segments[i] = ObjectCreate(segmentPrototype);
    }
    const list = (at, from) => {
      const length = words[listsAt + at];
      const result = new ArrayOf(length);
      for (let i = 0; i < length; ++i) result[i] = from[words[listsAt + at + 1 + i]];
      return result;
    };
    const hide = (object, key, value) =>
      defineProperty(object, key, { value, writable: false, enumerable: false, configurable: false });
    for (let i = 0; i < pathCount; ++i) {
      const at = pathsAt + i * 7;
      const path = paths[i];
      path.id = `s${i + 1}`;
      path.origin = origins[words[at]];
      path.upper = words[at + 1] ? paths[words[at + 1] - 1] : null;
      path.childCodePaths = list(words[at + 6], paths);
      const internal = {
        initialSegment: segments[words[at + 2]],
        finalSegments: list(words[at + 3], segments),
        returnedForkContext: list(words[at + 4], segments),
        thrownForkContext: list(words[at + 5], segments),
      };
      hide(path, "internal", internal);
    }
    for (let i = 0; i < segmentCount; ++i) {
      if (!isUsed(i)) continue;
      const at = segmentsAt + i * 8;
      const segment = segments[i];
      segment.id = `s${words[at] + 1}_${words[at + 1]}`;
      segment.nextSegments = list(words[at + 3], segments);
      segment.prevSegments = list(words[at + 4], segments);
      segment.allNextSegments = list(words[at + 5], segments);
      segment.allPrevSegments = list(words[at + 6], segments);
      segment.reachable = (words[at + 2] & 1) !== 0;
      hide(segment, "internal", { used: true, loopedPrevSegments: list(words[at + 7], segments) });
    }
    const result = [paths, segments, events];
    return result;
  }

  // ------------- tokens -------------

  const BOOLEAN_KINDS = [
    "Boolean",
    "Identifier",
    "JSXIdentifier",
    "JSXText",
    "Keyword",
    "Null",
    "Numeric",
    "PrivateIdentifier",
    "Punctuator",
    "RegularExpression",
    "String",
    "Template",
    "Line",
    "Block",
    "Shebang",
  ];
  const JSX_TEXT = 3;
  const PRIVATE_IDENTIFIER = 7;
  const REGULAR_EXPRESSION = 9;
  const TEMPLATE = 11;
  const LINE = 12;
  const BLOCK = 13;
  const SHEBANG = 14;

  const newList = () => ({ isLoaded: false, starts: null, ends: null, kinds: null, objects: null, all: null });
  let tokens = newList();
  let comments = newList();
  let decodedValues = null;
  let tokensAndComments = null;
  const otherLocs = new WeakSetOf();

  function readList(words, at, list) {
    const count = words[at++];
    const kindWords = (count + 3) >>> 2;
    if (!(2 * count + kindWords <= words.length - at)) throw notExpected("tokens");
    if (list !== null) {
      list.starts = words.subarray(at, at + count);
      list.ends = words.subarray(at + count, at + 2 * count);
      list.kinds = new Uint8Array(words.buffer, (at + 2 * count) * 4, count);
      list.objects = emptyOfLength(count);
      list.isLoaded = true;
    }
    return at + 2 * count + kindWords;
  }

  function load(isComments) {
    const buffer = isLinting ? ask(isComments ? 8 : 7) : null;
    if (buffer === null) throw new TypeError("No file is being linted");
    const words = new Uint32Array(buffer, 0, buffer.byteLength >>> 2);
    if (isComments) {
      readList(words, 0, comments);
      return;
    }
    let at = readList(words, 0, tokens);
    at = readList(words, at, comments.isLoaded ? null : comments);
    const count = words[at++];
    const values = new MapOf();
    const units = new Uint16Array(buffer, (at + 3 * count) * 4);
    for (let i = 0; i < count; ++i) {
      const end = words[at + 3 * i + 2];
      let value = "";
      for (let j = words[at + 3 * i + 1]; j < end; ++j) value += StringOf.fromCharCode(units[j]);
      mapSet(values, words[at + 3 * i], value);
    }
    decodedValues = values;
  }

  const loadTokens = () => {
    if (!tokens.isLoaded) load(false);
  };
  const loadComments = () => {
    if (!comments.isLoaded) load(true);
  };

  function slice(start, end) {
    if (end > fileText.length) end = fileText.length;
    if (start > end) start = end;
    return fileText.slice(start, end);
  }

  const oxlintLocs = new WeakMapOf();
  const oxlintTokenLocGetter = getOwnPropertyDescriptor(
    {
      get loc() {
        if (this === null || typeof this !== "object") throw new TypeError("Expected a token or a comment");
        let loc = weakGet(oxlintLocs, this);
        if (loc === undefined) {
          const range = this.range;
          loc = createLoc(OXLINT_LOC, NumberOf(range[0]), NumberOf(range[1]));
          weakSet(oxlintLocs, this, loc);
        }
        return loc;
      },
    },
    "loc",
  ).get;
  const oxlintLocProperty = { get: oxlintTokenLocGetter, enumerable: true, configurable: true };

  function createToken(list, index) {
    const start = list.starts[index];
    const end = list.ends[index];
    const kind = list.kinds[index];
    if (kind >= BOOLEAN_KINDS.length) throw notExpected("tokens");
    const isRegex = kind === REGULAR_EXPRESSION;
    const isComment = list === comments;
    const type = BOOLEAN_KINDS[kind];
    let value = !isComment && decodedValues !== null ? mapGet(decodedValues, index) : undefined;
    if (value === undefined) {
      switch (kind) {
        case PRIVATE_IDENTIFIER:
          value = slice(start + 1, end);
          break;
        case LINE: {
          const first = fileText.charCodeAt(start);
          value = slice(start + (first === 60 ? 4 : first === 45 ? 3 : 2), end);
          break;
        }
        case BLOCK:
          value = slice(start + 2, end < 2 ? 0 : end - 2);
          break;
        case SHEBANG:
          value = slice(start + 2, end);
          break;
        default:
          value = slice(start, end);
      }
    }
    const range = [start, end];
    let regex;
    if (isRegex) {
      let slash = Math.min(end, fileText.length);
      while (slash > start + 1 && fileText.charCodeAt(slash - 1) !== 47) --slash;
      const pattern = slice(start + 1, slash - 1);
      const flags = slice(slash, end);
      regex = isOxlint() ? { pattern, flags } : { flags, pattern };
    }
    let token;
    if (isOxlint()) {
      if (isComment) {
        token = ObjectCreate(oxlintCommentClass.prototype);
        token.type = type;
        token.value = value;
      } else {
        token = ObjectCreate(oxlintTokenClass.prototype);
        token.type = type;
        token.value = value;
        token.regex = regex;
      }
      token.start = start;
      token.end = end;
      token.range = range;
      defineProperty(token, "loc", oxlintLocProperty);
    } else if (!isEspree()) {
      token = { type };
      lazy(token, "loc");
      if (hasStartEnd()) {
        token.start = start;
        token.end = end;
      }
      token.range = range;
      if (isRegex) token.regex = regex;
      token.value = value;
    } else if (isComment) {
      token = { type, value, start, end, range };
      weakAdd(otherLocs, token);
      lazy(token, "loc");
    } else if (kind === TEMPLATE) {
      token = { type, value };
      weakAdd(otherLocs, token);
      lazy(token, "loc");
      token.start = start;
      token.end = end;
      token.range = range;
    } else {
      token = ObjectCreate(acornToken.prototype);
      token.type = type;
      token.value = value;
      token.start = start;
      token.end = end;
      lazy(token, "loc");
      token.range = range;
      if (isRegex) token.regex = regex;
    }
    list.objects[index] = token;
    return token;
  }

  const tokenAt = (list, index) => list.objects[index] ?? createToken(list, index);

  function arrayOfTokens(list, from, to) {
    const result = [];
    let count = 0;
    to = Math.min(to, list.objects.length);
    for (let index = Math.max(from, 0); index < to; ++index) result[count++] = tokenAt(list, index);
    return result;
  }

  function lowerBound(numbers, number) {
    let low = 0;
    let high = numbers.length;
    while (low < high) {
      const middle = (low + high) >> 1;
      if (numbers[middle] < number) low = middle + 1;
      else high = middle;
    }
    return low;
  }

  const search = (list, location) => (location !== location ? list.starts.length : lowerBound(list.starts, location));

  function indexAt(location) {
    if (!(location >= 0 && location <= 0xffffffff) || location !== Math.floor(location)) return -1;
    const index = lowerBound(tokens.starts, location);
    if (index < tokens.starts.length && tokens.starts[index] === location) return index;
    if (index !== 0 && tokens.ends[index - 1] - 1 === location) return index - 1;
    const comment = lowerBound(comments.starts, location);
    if (
      (comment < comments.starts.length && comments.starts[comment] === location) ||
      (comment !== 0 && comments.ends[comment - 1] - 1 === location)
    ) {
      return index;
    }
    return -1;
  }

  function firstIndex(location) {
    if (location === -1) return 0;
    if (isOxlint()) return lowerBound(tokens.starts, location);
    const count = tokens.starts.length;
    let index = indexAt(location);
    if (index !== -1) return index;
    index = indexAt(location - 1);
    if (index !== -1) {
      if (index >= count) return count;
      return tokens.starts[index] >= location ? index : index + 1;
    }
    return location === 0 ? 0 : count;
  }

  function lastIndex(location) {
    const count = tokens.starts.length;
    if (location === -1) return count - 1;
    if (isOxlint()) return lowerBound(tokens.ends, location + 1) - 1;
    let index = indexAt(location);
    if (index !== -1) return index - 1;
    index = indexAt(location - 1);
    if (index !== -1) {
      if (index >= count) return count - 1;
      return tokens.ends[index] > location ? index - 1 : index;
    }
    return location === 0 ? -1 : count - 1;
  }

  class Cursor {
    constructor(isForward, start, end, includeComments) {
      this.isForward = isForward;
      this.includeComments = includeComments;
      this.start = start;
      this.end = end;
      this.token = isForward ? firstIndex(start) : lastIndex(end);
      this.last = 0;
      this.comment = 0;
      if (!includeComments) this.last = isForward ? lastIndex(end) : firstIndex(start);
      else this.comment = isForward ? search(comments, start) : search(comments, end) - 1;
      this.isComment = false;
      this.index = 0;
    }

    next() {
      const token = this.token;
      const hasToken = token >= 0 && token < tokens.starts.length;
      if (!this.includeComments) {
        if (!hasToken || (this.isForward ? token > this.last : token < this.last)) return false;
        this.isComment = false;
        this.index = token;
        this.token += this.isForward ? 1 : -1;
        return true;
      }
      const comment = this.comment;
      const hasComment = comment >= 0 && comment < comments.starts.length;
      if (!hasToken && !hasComment) return false;
      let isToken;
      if (this.isForward) {
        isToken = hasToken && (!hasComment || tokens.starts[token] < comments.starts[comment]);
        this.index = isToken ? this.token++ : this.comment++;
        this.isComment = !isToken;
        return this.end === -1 || this.list().ends[this.index] <= this.end;
      }
      isToken = hasToken && (!hasComment || tokens.ends[token] > comments.ends[comment]);
      this.index = isToken ? this.token-- : this.comment--;
      this.isComment = !isToken;
      return this.start === -1 || this.list().starts[this.index] >= this.start;
    }

    list() {
      return this.isComment ? comments : tokens;
    }

    object() {
      return tokenAt(this.list(), this.index);
    }
  }

  function rangeOf(target, parameter) {
    if (target === null || target === undefined) {
      throw new TypeError(`${target} is not an object (evaluating '${parameter}.range')`);
    }
    return target.range;
  }

  function elementOf(range, index, parameter) {
    if (range === null || range === undefined) {
      throw new TypeError(`${range} is not an object (evaluating '${parameter}.range[${index}]')`);
    }
    return range[index];
  }

  const numberIn = (range, index, parameter) => NumberOf(elementOf(range, index, parameter));

  const INSIDE = 0;
  const BEFORE = 1;
  const AFTER = 2;
  const BETWEEN = 3;

  function readLocations(first, second, where, parameter = "node") {
    if (where === BETWEEN) parameter = "left";
    let range = rangeOf(first, parameter);
    const locations = { start: -1, end: -1 };
    if (where === INSIDE || where === BEFORE) {
      if (where === INSIDE) locations.start = elementOf(range, 0, parameter);
      else locations.end = elementOf(range, 0, parameter);
      if (where === INSIDE) locations.end = elementOf(range, 1, parameter);
      return locations;
    }
    locations.start = elementOf(range, 1, parameter);
    if (where === AFTER) return locations;
    range = rangeOf(second, "right");
    locations.end = elementOf(range, 0, "right");
    return locations;
  }

  function checkFilter(options) {
    if (options.filter !== null && typeof options.filter !== "function") {
      throw new Error("options.filter should be a function.");
    }
  }

  function readOptionsObject(value, key, options) {
    options.includeComments = !!value.includeComments;
    const number = value[key];
    options.number = number | 0;
    const filter = value.filter;
    if (filter) options.filter = filter;
    return number;
  }

  function readSkipOptions(value) {
    const options = { includeComments: false, number: 0, filter: null };
    if (value === undefined) return options;
    if (typeof value === "number") options.number = value | 0;
    else if (typeof value === "function") options.filter = value;
    else if (value) readOptionsObject(value, "skip", options);
    if (options.number < 0) throw new Error("options.skip should be zero or a positive integer.");
    checkFilter(options);
    return options;
  }

  function readCountOptions(value) {
    const options = { includeComments: false, number: -1, filter: null };
    if (value === undefined) return options;
    let isValid = true;
    if (typeof value === "number") {
      options.number = value | 0;
      isValid = options.number >= 0;
    } else if (typeof value === "function") options.filter = value;
    else if (value) {
      const count = readOptionsObject(value, "count", options);
      isValid = options.number >= 0;
      if (typeof count !== "number") options.number = -1;
    }
    if (!isValid) throw new Error("options.count should be zero or a positive integer.");
    checkFilter(options);
    return options;
  }

  function oneToken(isForward, locations, options) {
    const start = NumberOf(locations.start);
    const end = NumberOf(locations.end);
    loadTokens();
    const cursor = new Cursor(isForward, start, end, options.includeComments);
    let skip = options.number;
    const { filter } = options;
    while (cursor.next()) {
      if (filter !== null) {
        const token = cursor.object();
        if (!filter(token)) continue;
        if (!skip--) return token;
      } else if (!skip--) return cursor.object();
    }
    return null;
  }

  function someTokens(isForward, locations, options, onlyComments) {
    const found = [];
    let count = 0;
    if (options.number !== 0) {
      const start = NumberOf(locations.start);
      const end = NumberOf(locations.end);
      loadTokens();
      const cursor = new Cursor(isForward, start, end, options.includeComments);
      const { filter, number } = options;
      while (cursor.next()) {
        if (onlyComments && !cursor.isComment) continue;
        const token = cursor.object();
        if (filter !== null && !filter(token)) continue;
        found[count++] = token;
        if (count === number) break;
      }
    }
    return isForward ? found : reversed(found);
  }

  function reversed(array) {
    const count = array.length;
    const result = new ArrayOf(count);
    for (let i = 0; i < count; ++i) result[i] = array[count - 1 - i];
    return result;
  }

  function paddedTokens(locations, before, after) {
    if (typeof before !== "number" && before !== undefined) {
      return someTokens(true, locations, readCountOptions(before), false);
    }
    const start = NumberOf(locations.start);
    const end = NumberOf(locations.end);
    const beforeCount = typeof before === "number" ? before | 0 : 0;
    const afterCount = after | 0;
    loadTokens();
    const count = tokens.starts.length;
    const from = Math.max(0, firstIndex(start) - beforeCount);
    let to = Math.min(count - 1, lastIndex(end) + afterCount) + 1;
    if (to < 0) to += count;
    return arrayOfTokens(tokens, from, to);
  }

  function adjacentComments(isForward, locations) {
    const start = NumberOf(locations.start);
    const end = NumberOf(locations.end);
    loadTokens();
    const found = [];
    let count = 0;
    const cursor = new Cursor(isForward, start, end, true);
    while (cursor.next() && cursor.isComment) found[count++] = cursor.object();
    return isForward ? found : reversed(found);
  }

  const oneTokenMethod = (first, second, options, where, isForward) => {
    const locations = readLocations(first, second, where);
    return oneToken(isForward, locations, readSkipOptions(options));
  };
  const someTokensMethod = (first, second, options, where, isForward) => {
    const locations = readLocations(first, second, where);
    return someTokens(isForward, locations, readCountOptions(options), false);
  };
  const tokenOrCommentMethod = (node, skip, where, isForward) => {
    const locations = readLocations(node, skip, where);
    const options = { includeComments: true, number: skip | 0, filter: null };
    if (options.number < 0) throw new Error("options.skip should be zero or a positive integer.");
    return oneToken(isForward, locations, options);
  };

  function tokenOrCommentNextTo(nodeOrToken, isAfter) {
    const locations = readLocations(nodeOrToken, undefined, isAfter ? AFTER : BEFORE);
    return oneToken(isAfter, locations, { includeComments: true, number: 0, filter: null });
  }

  function commentsNextTo(nodeOrToken, isAfter) {
    const locations = readLocations(nodeOrToken, undefined, isAfter ? AFTER : BEFORE, "nodeOrToken");
    return adjacentComments(isAfter, locations);
  }

  function commentsInside(node) {
    const locations = readLocations(node, undefined, INSIDE);
    return someTokens(true, locations, { includeComments: true, number: -1, filter: null }, true);
  }

  function valueHasWhitespace(index) {
    const decoded = decodedValues !== null ? mapGet(decodedValues, index) : undefined;
    return /\s/.test(decoded ?? slice(tokens.starts[index], tokens.ends[index]));
  }

  function isSpaceBetween(first, second, looksIntoText) {
    const firstRange = rangeOf(first, "first");
    const firstStart = numberIn(firstRange, 0, "first");
    const secondRange = rangeOf(second, "second");
    const secondStart = numberIn(secondRange, 0, "second");
    let firstEnd;
    let secondEnd;
    const isFirstEndRead = firstStart <= secondStart;
    if (isFirstEndRead) {
      firstEnd = numberIn(firstRange, 1, "first");
      if (firstEnd >= secondStart) return false;
    }
    const isSecondEndRead = secondStart <= firstStart;
    if (isSecondEndRead) {
      secondEnd = numberIn(secondRange, 1, "second");
      if (secondEnd >= firstStart) return false;
    }
    if (!isFirstEndRead) firstEnd = numberIn(firstRange, 1, "first");
    if (!isSecondEndRead) secondEnd = numberIn(secondRange, 1, "second");
    loadTokens();

    const isInOrder = firstEnd <= secondStart;
    const startingStart = isInOrder ? firstStart : secondStart;
    const startingEnd = isInOrder ? firstEnd : secondEnd;
    const endingStart = isInOrder ? secondStart : firstStart;
    const endingEnd = isInOrder ? secondEnd : firstEnd;
    const final = new Cursor(true, endingStart, endingEnd, false);
    const hasFinal = final.next();
    const finalObject = isInOrder ? second : first;
    const isFinal = cursor =>
      hasFinal ? !cursor.isComment && cursor.index === final.index : cursor.list().objects[cursor.index] === finalObject;

    let currentEnd = startingEnd;
    const current = new Cursor(false, startingStart, startingEnd, false);
    if (current.next()) {
      if (isFinal(current)) return false;
      currentEnd = tokens.ends[current.index];
    } else if ((isInOrder ? first : second) === finalObject && !hasFinal) return false;
    while (true) {
      const next = new Cursor(true, currentEnd, -1, true);
      if (!next.next()) throw new TypeError("null is not an object (evaluating 'nextToken.range')");
      const list = next.list();
      if (currentEnd !== list.starts[next.index]) return true;
      if (isFinal(next)) return false;
      if (looksIntoText && !next.isComment && list.kinds[next.index] === JSX_TEXT && valueHasWhitespace(next.index)) {
        return true;
      }
      currentEnd = list.ends[next.index];
    }
  }

  function allOf(list) {
    if (list.all !== null) return list.all;
    const all = arrayOfTokens(list, 0, list.objects.length);
    if (isOxlint() && list === comments && list.objects.length === 0) freeze(all);
    return (list.all = all);
  }

  function allComments() {
    loadComments();
    return allOf(comments);
  }
  function allTokens() {
    loadTokens();
    return allOf(tokens);
  }

  const programTokensGetter = getOwnPropertyDescriptor(
    {
      get tokens() {
        return allTokens();
      },
    },
    "tokens",
  ).get;
  const programCommentsGetter = getOwnPropertyDescriptor(
    {
      get comments() {
        return allComments();
      },
    },
    "comments",
  ).get;

  function allTokensAndComments() {
    return (tokensAndComments ??= someTokens(
      true,
      { start: -1, end: -1 },
      { includeComments: true, number: -1, filter: null },
      false,
    ));
  }

  class TokenStore {
    constructor(tokens, comments) {}

    getTokenByRangeStart(offset, options) {
      const includeComments = options ? !!options.includeComments : false;
      loadTokens();
      if (typeof offset !== "number") {
        NumberOf(offset);
        return null;
      }
      const cursor = new Cursor(true, offset, -1, includeComments);
      if (!cursor.next() || cursor.list().starts[cursor.index] !== offset) return null;
      return cursor.object();
    }
    getFirstToken(node, options) {
      return oneTokenMethod(node, undefined, options, INSIDE, true);
    }
    getLastToken(node, options) {
      return oneTokenMethod(node, undefined, options, INSIDE, false);
    }
    getTokenBefore(node, options) {
      return oneTokenMethod(node, undefined, options, BEFORE, false);
    }
    getTokenAfter(node, options) {
      return oneTokenMethod(node, undefined, options, AFTER, true);
    }
    getFirstTokenBetween(left, right, options) {
      return oneTokenMethod(left, right, options, BETWEEN, true);
    }
    getLastTokenBetween(left, right, options) {
      return oneTokenMethod(left, right, options, BETWEEN, false);
    }
    getFirstTokens(node, options) {
      return someTokensMethod(node, undefined, options, INSIDE, true);
    }
    getLastTokens(node, options) {
      return someTokensMethod(node, undefined, options, INSIDE, false);
    }
    getTokensBefore(node, options) {
      return someTokensMethod(node, undefined, options, BEFORE, false);
    }
    getTokensAfter(node, options) {
      return someTokensMethod(node, undefined, options, AFTER, true);
    }
    getFirstTokensBetween(left, right, options) {
      return someTokensMethod(left, right, options, BETWEEN, true);
    }
    getLastTokensBetween(left, right, options) {
      return someTokensMethod(left, right, options, BETWEEN, false);
    }
    getTokens(node, before, after) {
      return paddedTokens(readLocations(node, before, INSIDE), before, after);
    }
    getTokensBetween(left, right, padding) {
      return paddedTokens(readLocations(left, right, BETWEEN), padding, padding);
    }
    commentsExistBetween(left, right) {
      let range = rangeOf(left, "left");
      const start = numberIn(range, 1, "left");
      loadComments();
      const index = search(comments, start);
      if (index >= comments.starts.length) return false;
      range = rangeOf(right, "right");
      const end = numberIn(range, 0, "right");
      return index < comments.starts.length && comments.ends[index] <= end;
    }
    getCommentsBefore(node) {
      return commentsNextTo(node, false);
    }
    getCommentsAfter(node) {
      return commentsNextTo(node, true);
    }
    getCommentsInside(node) {
      return commentsInside(node);
    }
  }

  // ------------- `sourceCode` -------------

  let hooks = null;
  let SourceCodeClass = null;
  const sourceCodes = new WeakSetOf();
  let lines = null;
  let lineStartIndices = null;
  let parserServices = null;
  let inlineConfigNodes = null;
  let configComments = null;
  let disableDirectives = null;

  function requireNode(node) {
    if (!node) throw new TypeError("Missing required argument: node.");
  }

  function linesOf() {
    if (lines !== null) return lines;
    const starts = linesStarts();
    const result = new ArrayOf(starts.length);
    for (let i = 0; i < starts.length; ++i) {
      const start = starts[i];
      let end = fileText.length;
      if (i + 1 < starts.length) {
        end = starts[i + 1] - 1;
        if (fileText.charCodeAt(end) === 10 && end > start && fileText.charCodeAt(end - 1) === 13) --end;
      }
      result[i] = fileText.slice(start, end);
    }
    return (lines = result);
  }

  function copyOfLineStarts() {
    if (lineStartIndices !== null) return lineStartIndices;
    const starts = linesStarts();
    const result = new ArrayOf(starts.length);
    for (let i = 0; i < starts.length; ++i) result[i] = starts[i];
    return (lineStartIndices = result);
  }

  function parserServicesOf() {
    if (hasTypes()) {
      const typed = hooks.typedServices();
      if (typed !== null && typeof typed === "object") return typed;
    }
    if (parserServices !== null) return parserServices;
    let services;
    if (isOxlint()) services = freeze({});
    else if (isEspree()) services = {};
    else {
      const options = hooks.parserOptions();
      services = {
        emitDecoratorMetadata: options.emitDecoratorMetadata === true,
        experimentalDecorators: options.experimentalDecorators === true,
        isolatedDeclarations: options.isolatedDeclarations === true,
        program: null,
        esTreeNodeToTSNodeMap: new WeakMapOf(),
        tsNodeToESTreeNodeMap: new WeakMapOf(),
      };
    }
    return (parserServices = services);
  }

  const SOURCE_CODE_PROPERTIES = [
    "isESTree",
    "hasBOM",
    "text",
    "ast",
    "parserServices",
    "scopeManager",
    "visitorKeys",
    "tokensAndComments",
    "lines",
    "lineStartIndices",
  ];

  function sourceCodeProperty(key) {
    switch (key) {
      case "isESTree":
        return true;
      case "hasBOM":
        return hasBOM();
      case "text":
        return fileText;
      case "ast":
        return hooks.program();
      case "parserServices":
        return parserServicesOf();
      case "scopeManager":
        if (isOxlint()) return hooks.scopeManagerOfOxlint;
        return scopes.manager ?? hooks.scopeManager();
      case "visitorKeys":
        return visitorKeysOf(layoutKind());
      case "tokensAndComments":
        return allTokensAndComments();
      case "lines":
        return linesOf();
      default:
        return copyOfLineStarts();
    }
  }

  function ensureScopes() {
    if (scopes.manager !== null) return;
    hooks.scopeManager();
    if (scopes.manager === null || scopes.globalScope === null) throw new TypeError("The scopes are not as expected");
  }

  const canBeHeldWeakly = value =>
    value !== null &&
    (typeof value === "object" ||
      typeof value === "function" ||
      (typeof value === "symbol" && Symbol.keyFor(value) === undefined));

  function acquireScope(node, inner) {
    if (!canBeHeldWeakly(node) || scopes.nodeToScope === null) return undefined;
    const found = weakGet(scopes.nodeToScope, node);
    if (!isArray(found)) return undefined;
    const length = found.length;
    for (let i = 0; i < length; ++i) {
      const candidate = found[inner ? length - 1 - i : i];
      if (length === 1) return candidate;
      if (candidate.type === "function" && candidate.functionExpressionScope) continue;
      return candidate;
    }
    return undefined;
  }

  const scopeCache = new WeakMapOf();

  function scopeOf(currentNode) {
    if (canBeHeldWeakly(currentNode)) {
      const cached = weakGet(scopeCache, currentNode);
      if (cached !== undefined) return cached;
    }
    ensureScopes();
    const inner = currentNode.type !== "Program";
    let found = scopes.globalScope;
    for (let node = currentNode; node; node = node.parent) {
      const acquired = acquireScope(node, inner);
      if (acquired) {
        found = acquired;
        if (acquired.type === "function-expression-name") found = acquired.childScopes[0];
        break;
      }
    }
    if (!canBeHeldWeakly(currentNode)) {
      throw new TypeError("WeakMap keys must be objects or non-registered symbols");
    }
    weakSet(scopeCache, currentNode, found);
    return found;
  }

  function lastDescendantsOf() {
    let last = tree.lastDescendants;
    if (last !== null) return last;
    const { parents } = tree;
    const count = parents.length;
    last = new Uint32Array(count);
    for (let id = count; id-- > 1; ) {
      if (!last[id]) last[id] = id;
      const parent = parents[id];
      if (parent < id && last[parent] < last[id]) last[parent] = last[id];
    }
    return (tree.lastDescendants = last);
  }

  function inlineConfigNodesOf() {
    if (inlineConfigNodes !== null) return inlineConfigNodes;
    const all = allComments();
    const buffer = isLinting ? ask(13) : null;
    configComments = buffer === null ? new Uint32Array(0) : new Uint32Array(buffer, 0, buffer.byteLength >>> 2);
    const count = Math.floor(configComments.length / 6);
    const result = new ArrayOf(count);
    for (let i = 0; i < count; ++i) result[i] = all[configComments[6 * i]];
    return (inlineConfigNodes = result);
  }

  const DIRECTIVE_TYPES = ["", "enable", "disable", "disable-line", "disable-next-line"];

  class SourceCode extends TokenStore {
    constructor(textOrConfig, astIfNoConfig) {
      super();
      for (let i = 0; i < SOURCE_CODE_PROPERTIES.length; ++i) {
        const key = SOURCE_CODE_PROPERTIES[i];
        if (key === "parserServices" && hasTypes()) {
          defineProperty(this, key, { get: parserServicesOf, enumerable: true });
        } else lazy(this, key, true);
      }
      weakAdd(sourceCodes, this);
      preventExtensions(this);
    }

    getText(node, beforeCount, afterCount) {
      if (!node) return fileText;
      const range = node.range;
      let start = NumberOf(range[0]);
      if (beforeCount) start -= beforeCount;
      if (start === start) start = Math.max(start, 0);
      let end = range[1];
      if (typeof end !== "number" || afterCount) end = end + (afterCount ? afterCount : 0);
      return fileText.slice(start, NumberOf(end));
    }
    getLines() {
      return linesOf();
    }
    getAllComments() {
      return allComments();
    }
    getNodeByRangeIndex(index) {
      hooks.program();
      if (typeof index === "bigint") index = NumberOf(index);
      index = +index;
      if (tree === null) return null;
      const { nodes, starts, ends } = tree;
      const last = lastDescendantsOf();
      const count = nodes.length;
      let result = null;
      for (let id = 0; id < count; ) {
        if (starts[id] <= index && index < ends[id]) result = nodes[id++];
        else id = Math.max(last[id], id) + 1;
      }
      return result;
    }
    isSpaceBetween(first, second) {
      return isSpaceBetween(first, second, false);
    }
    getLocFromIndex(index) {
      if (typeof index !== "number") throw new TypeError("Expected `index` to be a number.");
      const length = fileText.length;
      if (index < 0 || index > length) {
        throw new RangeError(`Index out of range (requested index ${index}, but source text has length ${length}).`);
      }
      return createPosition(index);
    }
    getIndexFromLoc(loc) {
      let line;
      let column;
      if (loc !== null && typeof loc === "object") {
        line = loc.line;
        if (typeof line === "number") column = loc.column;
      }
      if (typeof column !== "number") {
        throw new TypeError("Expected `loc` to be an object with numeric `line` and `column` properties.");
      }
      const starts = linesStarts();
      if (line <= 0) {
        throw new RangeError(`Line number out of range (line ${line} requested). Line numbers should be 1-based.`);
      }
      if (line > starts.length) {
        throw new RangeError(
          `Line number out of range (line ${line} requested, but only ${starts.length} lines present).`,
        );
      }
      if (column < 0) throw new RangeError(`Invalid column number (column ${column} requested).`);
      if (line !== Math.trunc(line)) return NaN;
      const isLast = line === starts.length;
      const start = starts[line - 1];
      const end = isLast ? fileText.length : starts[line];
      const index = start + column;
      if (isLast ? index > end : index >= end) {
        throw new RangeError(
          `Column number out of range (column ${column} requested, but the length of line ${line} is ${end - start}).`,
        );
      }
      return index;
    }
    getScope(node) {
      requireNode(node);
      return scopeOf(node);
    }
    getDeclaredVariables(node) {
      ensureScopes();
      const variables = canBeHeldWeakly(node) ? weakGet(scopes.declaredVariables, node) : undefined;
      return variables !== undefined ? variables : [];
    }
    getAncestors(node) {
      requireNode(node);
      const ancestors = [];
      let count = 0;
      while ((node = node.parent)) {
        ancestors[count++] = node;
        if (count > 0x100000) throw new RangeError("Out of memory");
      }
      return reversed(ancestors);
    }
    isGlobalReference(node) {
      requireNode(node);
      const type = node.type;
      if (!canBeHeldWeakly(node)) throw new TypeError("WeakMap keys must be objects or non-registered symbols");
      if (type !== "Identifier") return false;
      ensureScopes();
      const set = scopes.globalScope.set;
      const variable = set.get(node.name);
      if (!variable) return false;
      if (variable.defs.length > 0) return false;
      const references = variable.references;
      const count = references.length;
      for (let i = 0; i < count; ++i) {
        if (references[i].identifier === node) return true;
      }
      return false;
    }
    getLoc(node) {
      return node.loc;
    }
    getRange(node) {
      return node.range;
    }
    markVariableAsUsed(name, refNode = undefined) {
      const program = hooks.program();
      if (refNode === undefined) refNode = program;
      requireNode(refNode);
      let current = scopeOf(refNode);
      if (current.type === "global") {
        const children = current.childScopes;
        if (children.length > 0) {
          const first = children[0];
          if (first.block === program) current = first;
        }
      }
      while (current) {
        const variables = current.variables;
        const count = variables.length;
        for (let i = 0; i < count; ++i) {
          const variable = variables[i];
          if (variable.name !== name) continue;
          variable.eslintUsed = true;
          return true;
        }
        current = current.upper;
      }
      return false;
    }
    getInlineConfigNodes() {
      return inlineConfigNodesOf();
    }
    getDisableDirectives() {
      if (disableDirectives !== null) return disableDirectives;
      const nodes = inlineConfigNodesOf();
      const words = configComments;
      const problems = [];
      const directives = [];
      let problemCount = 0;
      let directiveCount = 0;
      for (let i = 0; i * 6 + 5 < words.length; ++i) {
        const at = i * 6;
        const label = words[at + 1];
        if (!label || label >= DIRECTIVE_TYPES.length) continue;
        const node = nodes[i];
        if (label === 3) {
          const loc = node.loc;
          if (loc.start.line !== loc.end.line) {
            problems[problemCount++] = {
              ruleId: null,
              message: "eslint-disable-line comment should not span multiple lines.",
              loc,
            };
            continue;
          }
        }
        directives[directiveCount++] = {
          type: DIRECTIVE_TYPES[label],
          node,
          value: slice(words[at + 2], words[at + 3]),
          justification: slice(words[at + 4], words[at + 5]),
        };
      }
      return (disableDirectives = { problems, directives });
    }
    getParent(node) {
      return node.parent;
    }
    getComments(node) {
      const type = node.type;
      if (type === "Program") {
        const leading = node.body.length == 0 ? node.comments : [];
        return { leading, trailing: [] };
      }
      const list =
        type === "BlockStatement" || type === "ClassBody"
          ? "body"
          : type === "ObjectExpression"
            ? "properties"
            : type === "ArrayExpression"
              ? "elements"
              : type === "SwitchStatement"
                ? "cases"
                : null;
      const trailing = [];
      let trailingCount = 0;
      if (list !== null && node[list].length == 0) {
        const inside = commentsInside(node);
        for (let i = 0; i < inside.length; ++i) trailing[trailingCount++] = inside[i];
      }
      const parent = node.parent;
      const isInner = !!parent && parent.type !== "Program";
      const collect = (isBefore, found) => {
        const edge = isBefore ? "start" : "end";
        let count = found.length;
        let token = node;
        while (true) {
          token = tokenOrCommentNextTo(token, !isBefore);
          if (!token) return;
          const type = token.type;
          if (type !== "Line" && type !== "Block" && type !== "Shebang") return;
          if (isInner) {
            const inner = NumberOf(token[edge]);
            const outer = NumberOf(parent[edge]);
            if (isBefore ? inner < outer : inner > outer) return;
          }
          found[count++] = token;
        }
      };
      const leading = [];
      collect(true, leading);
      collect(false, trailing);
      return { leading: reversed(leading), trailing };
    }
    getJSDocComment(node) {
      let parent = node.parent;
      const type = node.type;
      if (typeof type !== "string") return null;
      const typeOf = node => `${node.type}`;
      const before = astNode => {
        const token = tokenOrCommentNextTo(astNode, false);
        if (!token) return null;
        const line = NumberOf(astNode.loc.start.line);
        const tokenLine = NumberOf(token.loc.end.line);
        if (!(line - tokenLine <= 1)) return null;
        if (token.type !== "Block") return null;
        return `${token.value}`.startsWith("*") ? token : null;
      };
      if (type === "ClassDeclaration" || type === "FunctionDeclaration") {
        const parentType = typeOf(parent);
        const isExported =
          parentType === "ExportDefaultDeclaration" ||
          parentType === "ExportNamedDeclaration" ||
          parentType === "ExportAllDeclaration" ||
          parentType === "ExportSpecifier";
        return before(isExported ? parent : node);
      }
      if (type === "ClassExpression") return before(parent.parent);
      if (type !== "ArrowFunctionExpression" && type !== "FunctionExpression") return null;
      let parentType = typeOf(parent);
      if (parentType !== "CallExpression" && parentType !== "NewExpression") {
        while (parent) {
          if (commentsNextTo(parent, false).length > 0) break;
          parentType = typeOf(parent);
          if (parentType.includes("Function") || parentType === "MethodDefinition" || parentType === "Property") break;
          parent = parent.parent;
        }
        if (parent) {
          parentType = typeOf(parent);
          if (parentType !== "FunctionDeclaration" && parentType !== "Program") return before(parent);
        }
      }
      return before(node);
    }
    isSpaceBetweenTokens(first, second) {
      return isSpaceBetween(first, second, true);
    }
    getTokenOrCommentBefore(node, skip) {
      return tokenOrCommentMethod(node, skip, BEFORE, false);
    }
    getTokenOrCommentAfter(node, skip) {
      return tokenOrCommentMethod(node, skip, AFTER, true);
    }

    static splitLines(text) {
      if (text instanceof StringOf) text = text.valueOf();
      if (typeof text !== "string") {
        text.split;
        throw new TypeError("text.split is not a function");
      }
      const result = [];
      let count = 0;
      let start = 0;
      const length = text.length;
      for (let i = 0; i < length; ++i) {
        const character = text.charCodeAt(i);
        if (character !== 10 && character !== 13 && (character | 1) !== 0x2029) continue;
        result[count++] = text.slice(start, i);
        if (character === 13 && i + 1 < length && text.charCodeAt(i + 1) === 10) ++i;
        start = i + 1;
      }
      result[count] = text.slice(start, length);
      return result;
    }
  }

  function sourceCode(tokenStore, [program, scopeManager, parserOptions, typedServices, scopeManagerOfOxlint]) {
    hooks = { program, scopeManager, parserOptions, typedServices, scopeManagerOfOxlint };
    SourceCodeClass = SourceCode;
    return SourceCodeClass;
  }

  // ------------- `context.report()` -------------

  const HAS_ID = 1;
  const HAS_FIX = 2;
  const HAS_DATA = 4;

  class Writer {
    constructor() {
      this.bytes = null;
      this.view = null;
      this.length = 0;
    }
    reserve(more) {
      const needed = this.length + more;
      if (this.bytes !== null && needed <= this.bytes.length) return;
      const bytes = new Uint8Array(Math.max(needed, this.length * 2, 1024));
      if (this.length !== 0) bytes.set(this.bytes.subarray(0, this.length));
      this.bytes = bytes;
      this.view = new DataView(bytes.buffer);
    }
    word(value) {
      this.reserve(4);
      this.view.setUint32(this.length, value, true);
      this.length += 4;
    }
    number(value) {
      this.reserve(8);
      this.view.setFloat64(this.length, typeof value === "number" ? value : NaN, true);
      this.length += 8;
    }
    append(bytes) {
      this.reserve(bytes.length);
      this.bytes.set(bytes, this.length);
      this.length += bytes.length;
    }
    string(text) {
      const bytes = text.isWellFormed() ? encoder.encode(text) : encodeLoneSurrogates(text);
      this.word(bytes.length);
      this.append(bytes);
    }
    taken() {
      return this.length === 0 ? null : this.bytes.subarray(0, this.length);
    }
  }

  function encodeLoneSurrogates(text) {
    const result = [];
    let count = 0;
    for (let i = 0; i < text.length; ++i) {
      const character = text.codePointAt(i);
      if (character >= 0x10000) ++i;
      if (character < 0x80) {
        result[count++] = character;
        continue;
      }
      let more = character < 0x800 ? 1 : character < 0x10000 ? 2 : 3;
      result[count++] = ((0xff << (7 - more)) & 0xff) | (character >> (6 * more));
      while (more--) result[count++] = 0x80 | ((character >> (6 * more)) & 0x3f);
    }
    return new Uint8Array(result);
  }

  const reports = new Writer();
  let fixer = null;

  const stringify = value => JSON.stringify(value, null, 2) ?? "undefined";

  const toText = value => (typeof value === "symbol" ? StringOf(value) : `${value}`);

  function requireObject(value) {
    if (value !== null && (typeof value === "object" || typeof value === "function")) return;
    throw new TypeError(`${typeof value === "string" ? JSON.stringify(value) : StringOf(value)} is not an Object.`);
  }

  function interpolate(message, data) {
    if (!data) return message;
    let text;
    if (typeof message === "string") text = message;
    else if (message instanceof StringOf) text = message.valueOf();
    else {
      if (!message.includes("{{")) return message;
      throw new TypeError("message.replace is not a function");
    }
    let open = text.indexOf("{{");
    if (open === -1) return message;
    const length = text.length;
    let result = "";
    let copied = 0;
    while (open !== -1) {
      let close = open + 2;
      while (close < length && text[close] !== "{" && text[close] !== "}") ++close;
      if (close === open + 2 || close + 1 >= length || text[close] !== "}" || text[close + 1] !== "}") {
        open = text.indexOf("{{", open + 1);
        continue;
      }
      const term = text.slice(open + 2, close).trim();
      requireObject(data);
      if (term in data) {
        const replacement = `${data[term]}`;
        result += text.slice(copied, open) + replacement;
        copied = close + 2;
      }
      open = text.indexOf("{{", close + 2);
    }
    if (copied === 0) return text;
    return result + text.slice(copied);
  }

  function readEdit(fix, index) {
    const range = fix.range;
    if (range) {
      const start = range[0];
      if (typeof start === "number") {
        const end = range[1];
        if (typeof end === "number") return { start, end, index };
      }
    }
    throw new Error(`Fix has invalid range: ${stringify(fix)}`);
  }

  function cloneFix(fix, edit) {
    const text = fix.text;
    return { start: edit.start, end: edit.end, text: typeof text === "string" ? text : null };
  }

  function collect(iterable) {
    return Array.from(iterable);
  }

  function mergeFixes(iterable) {
    const fixes = collect(iterable);
    const count = fixes.length;
    const edits = [];
    let editCount = 0;
    let hasNotAFix = false;
    let notAFix;
    for (let i = 0; i < count; ++i) {
      const fix = fixes[i];
      if (!fix) {
        if (!hasNotAFix) notAFix = fix;
        hasNotAFix = true;
        continue;
      }
      edits[editCount++] = readEdit(fix, i);
    }
    if (count === 0) return null;
    if (count === 1) return hasNotAFix ? null : cloneFix(fixes[0], edits[0]);
    if (hasNotAFix) throw new TypeError(`${notAFix === null ? "null" : "undefined"} is not an object`);
    edits.sort((left, right) => left.start - right.start || left.end - right.end);
    const original = fileText;
    const start = edits[0].start;
    const end = edits[editCount - 1].end;
    let last = NumberOf.MIN_SAFE_INTEGER;
    let merged = "";
    for (let i = 0; i < editCount; ++i) {
      const edit = edits[i];
      if (!(edit.start >= last)) throw new Error("Fix objects must not be overlapped in a report.");
      if (edit.start >= 0) merged += original.slice(Math.max(0, start, last), edit.start);
      merged += fixes[edit.index].text;
      last = edit.end;
    }
    merged += original.slice(Math.max(0, start, last), end);
    return { start, end, text: merged };
  }

  function normalizeFixes(owner, make) {
    if (typeof make !== "function") return null;
    fixer ??= new RuleFixer({});
    const fix = Reflect.apply(make, owner, [fixer]);
    if (!fix) return null;
    requireObject(fix);
    if (Symbol.iterator in fix) return mergeFixes(fix);
    return cloneFix(fix, readEdit(fix, 0));
  }

  const canBeSent = fix => fix !== null && fix.text !== null;

  function writeFix(writer, fix) {
    writer.number(fix.start);
    writer.number(fix.end);
    writer.string(fix.text);
  }

  function messageOfDescriptor(descriptor, messages) {
    const messageId = descriptor.messageId;
    const hasId = !!messageId;
    if (hasId && !messages) {
      throw new TypeError("context.report() called with a messageId, but no messages were present in the rule metadata.");
    }
    const message = descriptor.message;
    if (!hasId) {
      if (message) return { message, messageId };
      throw new TypeError(
        "Missing `message` property in report() call; add a message that describes the linting problem.",
      );
    }
    if (message) throw new TypeError("context.report() called with a message and a messageId. Please only pass one.");
    if (hasOwn(messages, messageId)) return { message: messages[messageId], messageId };
    throw new TypeError(
      `context.report() called with a messageId of '${messageId}' which is not present in the 'messages' config: ${stringify(messages)}`,
    );
  }

  function validateSuggestion(suggestion, messages) {
    const messageId = suggestion.messageId;
    let text;
    if (messageId) {
      const hasMessages = !!messages;
      if (hasMessages) text = messages[messageId];
      if (!hasMessages || !text) {
        const id = `${messageId}`;
        if (!hasMessages) {
          throw new TypeError(
            `context.report() called with a suggest option with a messageId '${id}', but no messages were present in the rule metadata.`,
          );
        }
        throw new TypeError(
          `context.report() called with a suggest option with a messageId '${id}' which is not present in the 'messages' config: ${stringify(messages)}`,
        );
      }
      if (suggestion.desc) {
        throw new TypeError(
          "context.report() called with a suggest option that defines both a 'messageId' and an 'desc'. Please only pass one.",
        );
      }
    } else {
      text = suggestion.desc;
      if (!text) {
        throw new TypeError(
          "context.report() called with a suggest option that doesn't have either a `desc` or `messageId`",
        );
      }
    }
    const fix = suggestion.fix;
    if (typeof fix !== "function") {
      throw new TypeError(
        `context.report() called with a suggest option without a fix function. See: ${stringify(suggestion)}`,
      );
    }
    return { suggestion, messageId, text, fix };
  }

  function mapSuggestions(suggest, messages, writer, beforeFixes) {
    const suggested = [];
    let count = 0;
    const length = Math.min(Math.max(Math.trunc(+suggest.length) || 0, 0), NumberOf.MAX_SAFE_INTEGER);
    for (let i = 0; i < length; ++i) {
      if (i in suggest) suggested[count++] = validateSuggestion(suggest[i], messages);
    }
    beforeFixes();
    const mapped = { withFix: 0, written: 0 };
    if (!wantsFixes()) return mapped;
    for (let i = 0; i < count; ++i) {
      const { suggestion, messageId: id, text, fix: make } = suggested[i];
      const data = suggestion.data;
      const desc = interpolate(text, data);
      const fix = normalizeFixes(suggestion, make);
      if (fix === null) continue;
      ++mapped.withFix;
      if (typeof desc !== "string" || !canBeSent(fix)) continue;
      let json = null;
      if (data !== undefined) {
        try {
          json = JSON.stringify(data) ?? null;
        } catch {}
      }
      writer.word((typeof id === "string" ? HAS_ID : 0) | (json === null ? 0 : HAS_DATA));
      writer.string(desc);
      if (typeof id === "string") writer.string(id);
      if (json !== null) writer.string(json);
      writeFix(writer, fix);
      ++mapped.written;
    }
    return mapped;
  }

  function offsetForOxlint(position) {
    const line = position.line;
    const column = position.column;
    if (typeof line !== "number" || (line | 0) !== line || typeof column !== "number" || (column | 0) !== column) {
      throw new TypeError("Expected an object with integer `line` and `column` properties");
    }
    const starts = linesStarts();
    const length = fileText.length;
    const count = starts.length;
    if (line <= 0 || line > count) {
      if (!column && !line) return 0;
      if (!column && line === count + 1) return length;
      throw new RangeError(
        `Line number out of range (line ${line} requested). Line numbers should be 1-based, and less than or equal to number of lines in file (${count}).`,
      );
    }
    const offset = starts[line - 1] + column;
    if (offset < 0 || offset > length) throw new RangeError("Line/column pair translates to an out of range offset");
    return offset;
  }

  function rangeForOxlint(loc) {
    const isObject = value => value !== null && typeof value === "object";
    if (!isObject(loc)) throw new TypeError("`loc` must be an object if provided");
    if (!hasOwn(loc, "start")) {
      const offset = offsetForOxlint(loc);
      return [offset, offset];
    }
    const start = loc.start;
    const end = loc.end;
    if (!isObject(start)) throw new TypeError("`loc.start` must be an object");
    const from = offsetForOxlint(start);
    if (end === null || end === undefined) return [from, from];
    if (!isObject(end)) throw new TypeError("`loc.end` must be an object or null/undefined");
    return [from, offsetForOxlint(end)];
  }

  const rules = new WeakSetOf();

  function report(descriptor) {
    if (!weakHas(rules, this)) throw new TypeError("Expected a rule");
    const position = this.position;
    const meta = this.meta;
    const ofMeta = name => (meta === null || meta === undefined ? undefined : meta[name]);

    if (arguments.length !== 1) {
      let at = 0;
      const made = {};
      made.node = arguments[at++];
      if (typeof arguments[1] !== "string") made.loc = arguments[at++];
      made.message = arguments[at++];
      made.data = arguments[at++];
      made.fix = arguments[at++];
      descriptor = made;
    }
    if (descriptor === null || descriptor === undefined) throw new TypeError(`${descriptor} is not an object`);
    const messages = ofMeta("messages");

    const node = descriptor.node;
    let loc;
    let isLocRead = false;
    if (node) {
      if (typeof node !== "object") throw new Error("Node must be an object");
    } else {
      loc = descriptor.loc;
      isLocRead = true;
      if (!loc) throw new Error("Node must be provided when reporting error if location is not provided");
    }

    const computed = messageOfDescriptor(descriptor, messages);
    let message = computed.message;
    const messageId = computed.messageId;

    const suggest = descriptor.suggest;
    const hasSuggestions = !!suggest && isArray(suggest);

    let start = null;
    let line = null;
    let column = null;
    let endLine = null;
    let endColumn = null;
    let hasEnd = false;
    const locate = (isEnd, index) => {
      findPosition(index);
      if (isEnd) {
        endLine = positionLine;
        endColumn = positionColumn + 1;
      } else {
        line = positionLine;
        column = positionColumn + 1;
      }
    };
    let fix = null;
    const locateAndFix = () => {
      const data = descriptor.data;
      message = interpolate(message, data);
      if (!isLocRead) loc = descriptor.loc;
      const isOfNode = !loc;
      if (isOfNode) loc = node.loc;
      if (loc === null || loc === undefined) {
        const range = node.range;
        for (let i = 0; i < 2; ++i) locate(i === 1, NumberOf(range[i]));
      } else if (!isOfNode && isOxlint()) {
        const range = rangeForOxlint(loc);
        locate(false, range[0]);
        locate(true, range[1]);
      } else {
        start = loc.start;
        if (isOfNode || start) hasEnd = true;
        else start = loc;
      }
      if (!wantsFixes()) return;
      const make = descriptor.fix;
      if (make === undefined) return;
      fix = normalizeFixes(descriptor, make);
    };

    let suggestions = null;
    let mapped = null;
    if (hasSuggestions) {
      suggestions = new Writer();
      mapped = mapSuggestions(suggest, messages, suggestions, locateAndFix);
    } else locateAndFix();

    const messageString = toText(message);
    if (start !== null && start !== undefined) {
      line = start.line + 0;
      column = start.column + 1;
      if (hasEnd) {
        const end = loc.end;
        if (end) {
          endLine = end.line + 0;
          endColumn = end.column + 1;
        }
      }
    }

    const hasId = typeof messageId === "string";
    reports.word(typeof position === "number" ? position >>> 0 : 0);
    reports.word((hasId ? HAS_ID : 0) | (canBeSent(fix) ? HAS_FIX : 0));
    reports.number(line);
    reports.number(column);
    reports.number(endLine);
    reports.number(endColumn);
    reports.word(mapped === null ? 0 : mapped.written);
    reports.string(messageString);
    if (hasId) reports.string(messageId);
    if (canBeSent(fix)) writeFix(reports, fix);
    const bytes = suggestions === null ? null : suggestions.taken();
    if (bytes !== null) reports.append(bytes);

    if (fix !== null && !ofMeta("fixable")) {
      throw new Error('Fixable rules must set the `meta.fixable` property to "code" or "whitespace".');
    }
    if (mapped !== null && mapped.withFix !== 0 && ofMeta("hasSuggestions") !== true) {
      const docs = ofMeta("docs");
      if (docs && docs.suggestion !== undefined) {
        throw new Error(
          "Rules with suggestions must set the `meta.hasSuggestions` property to `true`. `meta.docs.suggestion` is ignored by ESLint.",
        );
      }
      throw new Error("Rules with suggestions must set the `meta.hasSuggestions` property to `true`.");
    }
  }

  function reporter(meta) {
    const rule = { position: 0, meta, report: undefined };
    weakAdd(rules, rule);
    const bound = report.bind(rule);
    defineProperty(bound, "length", { value: 0, configurable: true });
    defineProperty(bound, "name", { value: "report", configurable: true });
    rule.report = bound;
    return rule;
  }

  function sendReports() {
    const bytes = reports.taken();
    if (bytes !== null) ask(12, bytes);
    reports.length = 0;
  }

  function checkText(isRemove, text) {
    if (isRemove || typeof text === "string") return text;
    if (isBeforeESLint10() || isOxlint()) return `${text}`;
    throw new TypeError("'text' must be a string");
  }

  const fix = (range, text) => ({ range, text });

  class RuleFixer {
    #sourceCode = null;

    constructor({ sourceCode }) {}

    insertTextAfter(nodeOrToken, text) {
      text = checkText(false, text);
      if (!(#sourceCode in Object(this))) throw new TypeError("Cannot access invalid private field");
      return this.insertTextAfterRange(nodeOrToken.range, text);
    }
    insertTextAfterRange(range, text) {
      text = checkText(false, text);
      const index = range[1];
      return fix([index, index], text);
    }
    insertTextBefore(nodeOrToken, text) {
      text = checkText(false, text);
      if (!(#sourceCode in Object(this))) throw new TypeError("Cannot access invalid private field");
      return this.insertTextBeforeRange(nodeOrToken.range, text);
    }
    insertTextBeforeRange(range, text) {
      text = checkText(false, text);
      const index = range[0];
      return fix([index, index], text);
    }
    replaceText(nodeOrToken, text) {
      text = checkText(false, text);
      if (!(#sourceCode in Object(this))) throw new TypeError("Cannot access invalid private field");
      return this.replaceTextRange(nodeOrToken.range, text);
    }
    replaceTextRange(range, text) {
      return fix(range, checkText(false, text));
    }
    remove(nodeOrToken) {
      if (!(#sourceCode in Object(this))) throw new TypeError("Cannot access invalid private field");
      return this.removeRange(nodeOrToken.range);
    }
    removeRange(range) {
      return fix(range, "");
    }
  }

  // ------------- scopes -------------

  const NONE = 0xffffffff;
  const IS_TYPE = 1;
  const IS_VALUE = 2;
  const IS_USED = 4;
  const FIELD_NAMES = new MapOf(
    "$id set taints block through variables references variableScope upper isStrict thisFound childScopes __declaredVariables implicit name identifiers defs stack scope eslintUsed eslintExported eslintImplicitGlobalSetting eslintExplicitGlobal writeable isTypeVariable isValueVariable node parent index kind rest identifier from resolved flag writeExpr partial init tainted maybeImplicitGlobal pattern"
      .split(" ")
      .map(name => [name, true]),
  );
  const SCOPE_TYPES =
    "global module function function-expression-name block switch catch with for class class-field-initializer class-static-block tsModule tsEnum type conditionalType functionType mappedType".split(
      " ",
    );
  const DEFINITION_TYPES =
    "Variable Parameter FunctionName ClassName CatchClause ImportBinding TSEnumName TSEnumMemberName TSModuleName Type ImplicitGlobalVariable".split(
      " ",
    );
  const IMPLICIT_GLOBAL_VARIABLE = 10;
  const SHAPE_OF_LIB_VARIABLE = 2;
  const STRINGS = ["arguments", "readonly", "writable", "off", "var", "let", "const", "using", "await using"];

  const ESLINT_SCOPE = 0;
  const TYPESCRIPT_SCOPE = 1;
  const OXLINT_SCOPE = 2;
  const layoutsOfScopes = [null, null, null];

  const newScopes = () => ({
    manager: null,
    globalScope: null,
    nodeToScope: null,
    declaredVariables: null,
    variables: null,
    variableWords: null,
    declaredCount: 0,
    mentioned: null,
    mentionedNames: null,
    mentionedAreOfLib: null,
    known: null,
    globalSet: null,
    hasAllLibVariables: false,
    quietLibVariables: 0,
  });
  let scopes = newScopes();
  let libNames = null;

  function makeScopeShape(layout, flavor, group, index) {
    const espree = flavor === ESLINT_SCOPE;
    const classes = layout.classes;
    let keys = "";
    let type;
    switch (group) {
      case "scopes":
        type = classes[0][index];
        keys = espree
          ? "type set taints dynamic block through variables references variableScope functionExpressionScope directCallToEvalScope thisFound __left upper isStrict childScopes __declaredVariables"
          : "$id block childScopes functionExpressionScope isStrict leftToResolve references set through type upper variables variableScope";
        if (index === 0) keys += " implicit";
        break;
      case "variables":
        if ((index & 3) === 3 || (espree && index & 2) || (!espree && index & 4)) return null;
        type = classes[index & 2 ? 2 : 1];
        keys = espree
          ? "name identifiers references defs tainted stack scope"
          : "$id defs eslintUsed identifiers name references scope";
        if (index & 1) {
          keys +=
            flavor === OXLINT_SCOPE
              ? " writeable eslintImplicitGlobalSetting eslintExplicitGlobal eslintExplicitGlobalComments"
              : " eslintImplicitGlobalSetting eslintExplicitGlobal eslintExplicitGlobalComments writeable";
        }
        if (index & 2) {
          keys +=
            " writeable eslintExplicitGlobal eslintImplicitGlobalSetting eslintExplicitGlobalComments isTypeVariable isValueVariable";
        }
        if (index & 4) keys += " eslintUsed";
        if (index & 8) keys += " eslintExported";
        break;
      case "definitions":
        type = classes[3][index];
        keys = espree
          ? "type name node parent index kind"
          : "$id type name node parent isTypeDefinition isVariableDefinition";
        if (index === 1) keys += " rest";
        break;
      case "references":
        type = classes[4];
        if (!espree) keys = "$id from identifier init maybeImplicitGlobal resolved writeExpr";
        else {
          keys = "identifier from tainted resolved flag";
          if (index) keys += " writeExpr partial init";
          keys += " __maybeImplicitGlobal";
        }
        break;
      case "implicit":
        keys = espree ? "set variables left" : "leftToBeResolved set variables";
        break;
      default:
        keys = "node pattern";
    }
    let prototype = Object.prototype;
    if (group !== "implicit" && group !== "maybeImplicit") {
      if (type === null || (typeof type !== "object" && typeof type !== "function")) return null;
      prototype = type.prototype;
      if (prototype === null || typeof prototype !== "object") return null;
    }

    const constantOf = key => {
      if (group === "scopes") {
        if (key === "type") return SCOPE_TYPES[index];
        if (key === "dynamic") return index === 0 || SCOPE_TYPES[index] === "with";
        if (key === "functionExpressionScope") return SCOPE_TYPES[index] === "function-expression-name";
        if (key === "directCallToEvalScope") return false;
        if (key === "__left" || key === "leftToResolve") return null;
      }
      if (group === "definitions") {
        const kind = DEFINITION_TYPES[index];
        const isImplicit = index === IMPLICIT_GLOBAL_VARIABLE;
        if (key === "type") return kind;
        if (key === "isTypeDefinition") {
          return kind === "ClassName" || kind === "ImportBinding" || kind.startsWith("TS") || kind === "Type";
        }
        if (key === "isVariableDefinition") return kind !== "Type";
        if (key === "parent" && (isImplicit || (espree && index === 1))) return null;
        if (key === "kind" && (isImplicit || index === 1)) return null;
        if (key === "index" && isImplicit) return null;
      }
      return undefined;
    };
    const fieldOf = key => {
      if (group === "implicit" && key.startsWith("left")) return "through";
      return mapHas(FIELD_NAMES, key) ? key : null;
    };

    const program = [];
    const all = keys.split(" ");
    for (let i = 0; i < all.length; ++i) {
      const key = all[i];
      const constant = constantOf(key);
      const isLazy = group === "scopes" && index === 0 && flavor === TYPESCRIPT_SCOPE && key === "variables";
      program[i] = { key, constant, field: constant !== undefined || isLazy ? null : fieldOf(key), isLazy };
    }
    return { prototype, program };
  }

  function createShaped(shape) {
    const object = ObjectCreate(shape.prototype);
    const { program } = shape;
    for (let i = 0; i < program.length; ++i) {
      const { key, constant, isLazy } = program[i];
      if (isLazy) lazy(object, key);
      else object[key] = constant;
    }
    return object;
  }

  function fillShaped(object, shape, valueOf) {
    const { program } = shape;
    for (let i = 0; i < program.length; ++i) {
      const { key, field } = program[i];
      if (field !== null) object[key] = valueOf(field);
    }
    return object;
  }

  function scopeShape(flavor, group, index) {
    const layout = layoutsOfScopes[flavor];
    const key = `${group} ${index}`;
    let shape = mapGet(layout.shapes, key);
    if (shape === undefined) {
      shape = makeScopeShape(layout, flavor, group, index);
      if (shape === null) throw new TypeError("The scopes are not as expected");
      mapSet(layout.shapes, key, shape);
    }
    return shape;
  }

  function setScopeClasses(flavor, classes) {
    const layout = (layoutsOfScopes[flavor] ??= { classes, shapes: new MapOf() });
    if (layout.classes !== classes) throw new TypeError("The scopes are not as expected");
  }

  function libName(id) {
    let name = libNames[id];
    if (name === undefined) {
      const buffer = ask(17, new Uint32Array([id]));
      if (buffer === null) return null;
      const bytes = new Uint8Array(buffer);
      name = libNames[id] = latin1(bytes, 0, bytes.length);
    }
    return name;
  }

  function makeQuietLibVariable(name, entry) {
    const shape = scopeShape(TYPESCRIPT_SCOPE, "variables", SHAPE_OF_LIB_VARIABLE);
    const id = scopes.variables.length + ++scopes.quietLibVariables;
    return fillShaped(createShaped(shape), shape, field => {
      switch (field) {
        case "$id":
          return id;
        case "name":
          return name;
        case "defs":
        case "identifiers":
        case "references":
          return [];
        case "scope":
          return scopes.globalScope;
        case "eslintImplicitGlobalSetting":
          return "readonly";
        case "eslintExplicitGlobal":
          return undefined;
        case "isTypeVariable":
          return (entry & IS_TYPE) !== 0;
        case "isValueVariable":
          return (entry & IS_VALUE) !== 0;
        default:
          return false;
      }
    });
  }

  function addAllLibVariables() {
    if (scopes.hasAllLibVariables) return null;
    scopes.hasAllLibVariables = true;
    const buffer = ask(16);
    if (buffer === null || buffer.byteLength < 8) throw new TypeError("The scopes are not as expected");
    const words = new Uint32Array(buffer, 0, buffer.byteLength >>> 2);
    const { known, mentioned, mentionedNames, mentionedAreOfLib, globalSet } = scopes;
    const others = new Set();
    for (let i = 0; i < mentioned.length; ++i) {
      if (!mentionedAreOfLib[i]) others.add(mentioned[i]);
    }
    const all = [];
    const names = [];
    let count = 0;
    for (let i = 2; i < words.length; ++i) {
      const entry = words[i];
      const name = libName(entry >>> 2);
      if (name === null) continue;
      let variable = mapGet(known, name);
      if (variable === undefined) variable = makeQuietLibVariable(name, entry);
      else if (others.has(variable)) continue;
      all[count] = variable;
      names[count++] = name;
    }
    for (let i = 0; i < mentioned.length; ++i) {
      if (mentionedAreOfLib[i]) continue;
      all[count] = mentioned[i];
      names[count++] = mentionedNames[i];
    }
    const isEmpty = mapSize(globalSet) === 0;
    for (let i = 0; i < count; ++i) {
      if (!isEmpty && mapHas(globalSet, names[i])) continue;
      mapSet(globalSet, names[i], all[i]);
    }
    const descriptor = getOwnPropertyDescriptor(scopes.globalScope, "variables");
    if (descriptor !== undefined && descriptor.writable) scopes.globalScope.variables = all;
    return all;
  }

  function addLibVariables(set) {
    if (set === scopes.globalSet) addAllLibVariables();
  }

  function globalVariable(name, set) {
    if (scopes.hasAllLibVariables || typeof name !== "string" || set !== scopes.globalSet) return undefined;
    const made = mapGet(scopes.known, name);
    if (made !== undefined) return made;
    if (!/^[\x00-\x7f]*$/.test(name)) return undefined;
    const buffer = ask(18, name);
    if (buffer === null || buffer.byteLength !== 4) return undefined;
    const entry = new Uint32Array(buffer)[0];
    const known = libName(entry >>> 2);
    if (known === null) return undefined;
    const variable = makeQuietLibVariable(known, entry);
    mapSet(scopes.known, known, variable);
    return variable;
  }

  function makeScopes(classes, names, wantsFlags) {
    const bad = () => new TypeError("The scopes are not as expected");
    if (!isArray(classes) || classes.length !== 6 || tree === null || !isArray(names) || !isLinting) throw bad();
    const buffer = ask(9);
    if (buffer === null || buffer.byteLength < 44) throw bad();
    const words = new Uint32Array(buffer, 0, buffer.byteLength >>> 2);
    const scopeCount = words[0];
    const declaredCount = words[1];
    const variableCount = words[2];
    const definitionCount = words[3];
    const referenceCount = words[4];
    const implicitCount = words[5];
    const listedList = words[7];
    const nodeToScopeList = words[8];
    const declaredVariablesList = words[9];
    const keptImplicitCount = words[10];
    const scopesAt = 11;
    const variablesAt = scopesAt + scopeCount * 9;
    const definitionsAt = variablesAt + variableCount * 8;
    const referencesAt = definitionsAt + definitionCount * 7;
    const implicitAt = referencesAt + referenceCount * 6;
    const listsAt = implicitAt + implicitCount;
    if (listsAt + words[6] > words.length || scopeCount === 0) throw bad();
    const flavor = isOxlint() ? OXLINT_SCOPE : isEspree() ? ESLINT_SCOPE : TYPESCRIPT_SCOPE;
    const makesLibVariables = flavor === TYPESCRIPT_SCOPE;
    if (makesLibVariables && libNames === null) {
      const libs = ask(16);
      if (libs === null || libs.byteLength < 8) throw bad();
      libNames = emptyOfLength(new Uint32Array(libs, 0, 1)[0]);
    }
    setScopeClasses(flavor, classes);
    const { nodes } = tree;
    const text = fileText;

    const lengthOf = at => words[listsAt + at];
    const item = (at, index) => words[listsAt + at + 1 + index];
    const listOf = (at, from) => {
      const length = lengthOf(at);
      const result = new ArrayOf(length);
      for (let i = 0; i < length; ++i) result[i] = from[item(at, i)];
      return result;
    };
    const nodeOrNull = id => (id === NONE ? null : nodes[id]);
    const stringOfUnits = at => {
      const length = lengthOf(at);
      let result = "";
      for (let i = 0; i < length; ++i) result += StringOf.fromCharCode(item(at, i));
      return result;
    };
    const nameOfNode = id => {
      const node = nodes[id];
      if (node === null || typeof node !== "object") return undefined;
      const value = hasOwn(node, "name") ? node.name : hasOwn(node, "value") ? node.value : undefined;
      if (hasOwn(node, "name")) return value;
      return value === null || (typeof value !== "object" && typeof value !== "symbol") ? `${value}` : undefined;
    };
    const nameOf = word => {
      const number = word >>> 2;
      switch (word & 3) {
        case 0:
          return nameOfNode(number);
        case 1:
          return number === 0 ? STRINGS[0] : stringOfUnits(number);
        case 2:
          return names[number];
        default: {
          const start = item(number, 0);
          const end = item(number, 1);
          return text.slice(Math.min(start, end), end);
        }
      }
    };

    const madeScopes = emptyOfLength(scopeCount);
    const variables = emptyOfLength(variableCount + implicitCount);
    const definitions = emptyOfLength(definitionCount);
    const references = emptyOfLength(referenceCount);
    const declaredVariables = new WeakMapOf();

    const scopeShapes = [];
    for (let i = 0; i < scopeCount; ++i) {
      const kind = words[scopesAt + i * 9] & 255;
      scopeShapes[i] = scopeShape(flavor, "scopes", kind);
      madeScopes[i] = createShaped(scopeShapes[i]);
    }
    const variableShapes = [];
    for (let i = 0; i < variableCount; ++i) {
      variableShapes[i] = scopeShape(flavor, "variables", words[variablesAt + i * 8 + 6] >>> 8);
      variables[i] = createShaped(variableShapes[i]);
    }
    const implicitVariableShape = scopeShape(flavor, "variables", 0);
    for (let i = 0; i < implicitCount; ++i) variables[variableCount + i] = createShaped(implicitVariableShape);
    const definitionShapes = [];
    for (let i = 0; i < definitionCount; ++i) {
      definitionShapes[i] = scopeShape(flavor, "definitions", words[definitionsAt + i * 7]);
      definitions[i] = createShaped(definitionShapes[i]);
    }
    const referenceShapes = [];
    for (let i = 0; i < referenceCount; ++i) {
      const writes = words[referencesAt + i * 6 + 1] & 2 ? 1 : 0;
      referenceShapes[i] = scopeShape(flavor, "references", writes);
      references[i] = createShaped(referenceShapes[i]);
    }

    for (let i = 0; i < definitionCount; ++i) {
      const at = definitionsAt + i * 7;
      const name = words[at + 1];
      if (name === NONE) continue;
      const hasParent = !(words[at + 5] & 2);
      fillShaped(definitions[i], definitionShapes[i], field => {
        switch (field) {
          case "$id":
            return i + 1;
          case "name":
            return nodes[name];
          case "node":
            return nodeOrNull(words[at + 2]);
          case "parent":
            return hasParent ? nodeOrNull(words[at + 3]) : undefined;
          case "index":
            return !hasParent ? undefined : words[at + 4] === NONE ? null : words[at + 4];
          case "kind":
            return !hasParent ? undefined : words[at + 6] ? STRINGS[3 + words[at + 6]] : null;
          default:
            return (words[at + 5] & 1) !== 0;
        }
      });
    }
    for (let i = 0; i < referenceCount; ++i) {
      const at = referencesAt + i * 6;
      const flags = words[at + 1];
      const writes = (flags & 2) !== 0;
      fillShaped(references[i], referenceShapes[i], field => {
        switch (field) {
          case "$id":
            return i + 1;
          case "identifier":
            return nodes[words[at]];
          case "from":
            return madeScopes[words[at + 4]];
          case "resolved":
            return words[at + 3] === NONE ? null : variables[words[at + 3]];
          case "flag":
            return flags & 3;
          case "writeExpr":
            return writes ? nodeOrNull(words[at + 2]) : undefined;
          case "partial":
            return (flags & 512) !== 0;
          case "init":
            return writes ? (flags & 8) !== 0 : undefined;
          case "tainted":
            return (flags & 1024) !== 0;
          default:
            if (words[at + 5] !== NONE) {
              const shape = scopeShape(flavor, "maybeImplicit", 0);
              return fillShaped(createShaped(shape), shape, field =>
                field === "node" ? nodes[words[at + 5]] : nodes[words[at]],
              );
            }
            return flags & 2048 ? null : undefined;
        }
      });
    }
    for (let i = 0; i < variableCount; ++i) {
      const at = variablesAt + i * 8;
      const flags = words[at + 2];
      const settings = words[at + 6];
      fillShaped(variables[i], variableShapes[i], field => {
        switch (field) {
          case "$id":
            return i + 1;
          case "name":
            return nameOf(words[at]);
          case "identifiers":
            return listOf(words[at + 5], nodes);
          case "references":
            return listOf(words[at + 4], references);
          case "defs":
            return listOf(words[at + 3], definitions);
          case "stack":
            return (flags & 256) !== 0;
          case "tainted":
            return (flags & 512) !== 0;
          case "scope":
            return madeScopes[words[at + 1]];
          case "eslintUsed":
            return (flags & IS_USED) !== 0;
          case "eslintExported":
            return true;
          case "eslintImplicitGlobalSetting":
            return (settings & 3) === 3 ? undefined : STRINGS[1 + (settings & 3)];
          case "eslintExplicitGlobal":
            return settings & 8 ? (settings & 16) !== 0 : undefined;
          case "writeable":
            return (settings & 4) !== 0;
          case "isTypeVariable":
            return (flags & IS_TYPE) !== 0;
          default:
            return (flags & IS_VALUE) !== 0;
        }
      });
    }
    const implicitDefinitionShape = scopeShape(flavor, "definitions", IMPLICIT_GLOBAL_VARIABLE);
    for (let i = 0; i < implicitCount; ++i) {
      const pairs = words[implicitAt + i];
      const half = lengthOf(pairs) / 2;
      fillShaped(variables[variableCount + i], implicitVariableShape, field => {
        switch (field) {
          case "$id":
            return variableCount + i + 1;
          case "name":
            return nameOfNode(item(pairs, 0));
          case "references":
            return [];
          case "identifiers": {
            const result = new ArrayOf(half);
            for (let k = 0; k < half; ++k) result[k] = nodes[item(pairs, 2 * k)];
            return result;
          }
          case "defs": {
            const result = new ArrayOf(half);
            for (let k = 0; k < half; ++k) {
              result[k] = fillShaped(createShaped(implicitDefinitionShape), implicitDefinitionShape, field =>
                field === "name"
                  ? nodes[item(pairs, 2 * k)]
                  : field === "node"
                    ? nodeOrNull(item(pairs, 2 * k + 1))
                    : definitionCount + k + 1,
              );
            }
            return result;
          }
          case "stack":
            return true;
          case "scope":
            return madeScopes[0];
          default:
            return false;
        }
      });
    }
    const globalSetPrototype = classes[5];
    let setOfGlobalScope = null;
    const mapOf = (map, at) => {
      const length = lengthOf(at);
      for (let i = 0; i < length; ++i) {
        const variable = variables[item(at, i)];
        mapSet(map, variable.name, variable);
      }
      return map;
    };
    for (let i = 0; i < scopeCount; ++i) {
      const at = scopesAt + i * 9;
      const flags = words[at];
      fillShaped(madeScopes[i], scopeShapes[i], field => {
        switch (field) {
          case "$id":
            return i + 1;
          case "set": {
            if (i !== 0) return mapOf(new MapOf(), words[at + 6]);
            setOfGlobalScope = new globalSetPrototype.constructor();
            return makesLibVariables ? setOfGlobalScope : mapOf(setOfGlobalScope, words[at + 6]);
          }
          case "taints": {
            const taints = new MapOf();
            if (flags & 1024) mapSet(taints, STRINGS[0], true);
            const list = words[at + 4];
            const length = lengthOf(list);
            for (let k = 0; k < length; ++k) mapSet(taints, variables[item(list, k)].name, true);
            return taints;
          }
          case "block":
            return nodes[words[at + 1]];
          case "through":
            return listOf(words[at + 8], references);
          case "variables":
            return listOf(words[at + 6], variables);
          case "references":
            return listOf(words[at + 7], references);
          case "variableScope":
            return madeScopes[words[at + 3]];
          case "upper":
            return words[at + 2] === NONE ? null : madeScopes[words[at + 2]];
          case "isStrict":
            return (flags & 256) !== 0;
          case "thisFound":
            return (flags & 512) !== 0;
          case "childScopes":
            return listOf(words[at + 5], madeScopes);
          case "__declaredVariables":
            return declaredVariables;
          default: {
            const shape = scopeShape(flavor, "implicit", 0);
            const kept = new ArrayOf(keptImplicitCount);
            for (let k = 0; k < keptImplicitCount; ++k) kept[k] = variables[variableCount + k];
            return fillShaped(createShaped(shape), shape, field => {
              if (field === "set") {
                const set = new MapOf();
                for (let k = 0; k < keptImplicitCount; ++k) mapSet(set, kept[k].name, kept[k]);
                return set;
              }
              if (field === "variables") return kept;
              return listOf(words[at + 8], references);
            });
          }
        }
      });
    }

    const weakMapOf = (map, list, from) => {
      const length = lengthOf(list);
      for (let i = 0; i < length; i += 2) {
        const node = nodes[item(list, i)];
        if (node !== null && typeof node === "object") weakSet(map, node, listOf(item(list, i + 1), from));
      }
      return map;
    };
    weakMapOf(declaredVariables, declaredVariablesList, variables);
    const nodeToScope = weakMapOf(new WeakMapOf(), nodeToScopeList, madeScopes);
    const listed = listOf(listedList, madeScopes);

    const globalScope = madeScopes[0];
    const variableWords = words.subarray(variablesAt, definitionsAt);
    scopes.globalScope = globalScope;
    scopes.nodeToScope = nodeToScope;
    scopes.declaredVariables = declaredVariables;
    scopes.variables = variables;
    scopes.variableWords = variableWords;
    scopes.declaredCount = declaredCount;
    const ofGlobalScope = words[scopesAt + 6];
    if (makesLibVariables) {
      const mentioned = listOf(ofGlobalScope, variables);
      const length = mentioned.length;
      const mentionedNames = new ArrayOf(length);
      const mentionedAreOfLib = new ArrayOf(length);
      for (let i = 0; i < length; ++i) {
        mentionedNames[i] = mentioned[i].name;
        mentionedAreOfLib[i] = ((variableWords[item(ofGlobalScope, i) * 8 + 6] >>> 8) & SHAPE_OF_LIB_VARIABLE) !== 0;
      }
      scopes.mentioned = mentioned;
      scopes.mentionedNames = mentionedNames;
      scopes.mentionedAreOfLib = mentionedAreOfLib;
      scopes.known = mapOf(new MapOf(), ofGlobalScope);
      scopes.globalSet = setOfGlobalScope;
      scopes.hasAllLibVariables = false;
    }

    let flags;
    if (wantsFlags) {
      flags = new Uint32Array(referenceCount);
      for (let i = 0; i < referenceCount; ++i) flags[i] = words[referencesAt + i * 6 + 1];
    }
    const explicit = [];
    let explicitCount = 0;
    const globals = lengthOf(ofGlobalScope);
    for (let i = 0; i < globals; ++i) {
      const index = item(ofGlobalScope, i);
      const at = variablesAt + index * 8;
      if (!(words[at + 6] & 16)) continue;
      const list = words[at + 7];
      const length = lengthOf(list);
      const starts = new ArrayOf(length);
      for (let k = 0; k < length; ++k) starts[k] = item(list, k);
      explicit[explicitCount++] = variables[index];
      explicit[explicitCount++] = starts;
    }
    const result = [listed, nodeToScope, declaredVariables, flags, explicit];
    return result;
  }

  function usedVariables() {
    const { variables, variableWords, declaredCount } = scopes;
    if (variables === null) return undefined;
    const used = [];
    let count = 0;
    for (let index = 0; index < declaredCount; ++index) {
      if (variableWords[index * 8 + 2] & IS_USED) continue;
      if (variables[index].eslintUsed) used[count++] = index;
    }
    return count === 0 ? undefined : used;
  }

  function setScopeManager(manager) {
    if (manager !== null && typeof manager === "object") scopes.manager = manager;
  }

  // ------------- what the program calls -------------

  native.setCompute((object, key) => {
    if (key === "loc") {
      if (weakHas(sourceCodes, object)) return undefined;
      if (!weakHas(otherLocs, object)) return createLocOf(object);
      const range = object.range;
      return createLoc(ESPREE_OTHER_LOC, NumberOf(range[0]), NumberOf(range[1]));
    }
    if (weakHas(sourceCodes, object)) return sourceCodeProperty(key);
    if (key === "comments") return allComments();
    if (key === "tokens") return allTokens();
    if (object !== scopes.globalScope) return undefined;
    return addAllLibVariables() ?? undefined;
  });

  function reset(text, flags) {
    fileText = text;
    fileFlags = flags;
    isLinting = true;
    lineStarts = null;
    reports.length = 0;
    fixer = null;
    scopes = newScopes();
    lines = null;
    lineStartIndices = null;
    parserServices = null;
    inlineConfigNodes = null;
    configComments = null;
    disableDirectives = null;
    tree = null;
    tokens = newList();
    comments = newList();
    decodedValues = null;
    tokensAndComments = null;
  }

  function beginFile(text, flags) {
    if (typeof text !== "string" || typeof flags !== "number") throw new TypeError("Expected a text and flags");
    reset(text, flags >>> 0);
  }

  function endFile() {
    reset("", 0);
    isLinting = false;
  }

  function listen(words, length) {
    const bad = () => new TypeError("The calls are not as expected");
    if (!(words instanceof Uint32Array) || typeof length !== "number" || !isLinting) throw bad();
    const buffer = ask(14, words.subarray(0, Math.min(words.length, length >>> 0)));
    if (buffer === null || buffer.byteLength < 8) throw bad();
    const header = new Uint32Array(buffer, 0, 2);
    const callWords = header[0];
    const treeBytes = header[1];
    if (callWords % 2 !== 0 || 8 + callWords * 4 + treeBytes !== buffer.byteLength) throw bad();
    const result = [new Uint32Array(buffer.slice(8, 8 + callWords * 4)), undefined];
    if (treeBytes !== 0) {
      const nodes = makeNodes(buffer, 8 + callWords * 4, treeBytes);
      const count = nodes.length;
      const copy = new ArrayOf(count);
      for (let i = 0; i < count; ++i) copy[i] = nodes[i];
      result[1] = copy;
    }
    return result;
  }

  function defineNodes(accessors) {
    if (accessors === null || typeof accessors !== "object" || layoutData !== null) {
      throw new TypeError("The layouts are not as expected");
    }
    layoutData = loadLayouts();
    deprecated = accessors;
  }

  function typeId(name) {
    if (typeof name !== "string" || layoutData === null) return undefined;
    const names = layoutData.typeNames;
    for (let i = 0; i < names.length; ++i) {
      if (names[i] === name) return i;
    }
    return undefined;
  }

  function visitorKeys(kind) {
    kind = typeof kind === "number" ? kind >>> 0 : 0;
    if (kind >= 3 || layoutData === null) throw new TypeError("The layouts are not as expected");
    return visitorKeysOf(kind);
  }

  Object.assign(native, {
    shape,
    listen,
    defineNodes,
    typeId,
    visitorKeys,
    codePaths,
    beginFile,
    endFile,
    reporter,
    sendReports,
    TokenStore,
    sourceCode,
    scopes: makeScopes,
    globalVariable,
    addLibVariables,
    usedVariables,
    setScopeManager,
  });
}
