import { line as once, prelude, program, text, type Node } from "./programs";
export { program, text, type Node };
export const line = (node: Node | string, times = 1) =>
  times === 1 ? once(node) : prelude + "function hot(turn){" + text(node).replaceAll("\n", " ") + `}var all=[];for(var turn=0;turn<${times};turn++){L=[];F=300;try{hot(turn)}catch(e){l('top',e)}var now=L.join(' ');if(all[all.length-1]!==now)all.push(turn+' '+now)}out={toString(){return all.join(' | ')}}`;
