import { BlockList, SocketAddress } from "node:net"; const b = new BlockList(); b.addAddress("1.2.3.4"); console.log(b.check("1.2.3.4"), b.check("1.2.3.5"));
