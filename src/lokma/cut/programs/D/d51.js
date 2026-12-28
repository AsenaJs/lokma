import {watch} from "node:fs"; const w=watch(".",{ignore:"*.txt"},()=>{}); w.close(); console.log("ok");
