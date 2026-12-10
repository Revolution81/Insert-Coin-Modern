"""A small Electrum server for the tests: a made-up chain in memory, the
protocol methods the wallet uses, TCP or TLS. Broadcast transactions are
checked the way a node would for these scripts: every input's coin exists
and is unspent (or spent by a replaceable one that pays less fee), and every
P2WPKH / P2TR key-path signature verifies (embit's sighash)."""
import hashlib
import json
import os
import socketserver
import ssl
import tempfile
import threading

from embit import ec
from embit.script import Script, p2pkh
from embit.transaction import Transaction, TransactionInput, TransactionOutput


def scripthash(spk: bytes) -> str:
    return hashlib.sha256(spk).digest()[::-1].hex()


class Chain:
    def __init__(self, tip=200000):
        self.txs = {}          # txid -> (Transaction, height)
        self.tip = tip
        self.broadcasts = []
        self.lock = threading.Lock()
        self.n = 0

    def fund(self, spk: bytes, sats: int, height: int = 0) -> str:
        """a transaction from outside paying sats to spk"""
        self.n += 1
        src = hashlib.sha256(b"outside %d" % self.n).digest()
        tx = Transaction(vin=[TransactionInput(src, 0)], vout=[TransactionOutput(sats, Script(spk))])
        txid = tx.txid().hex()
        self.txs[txid] = (tx, height)
        return txid

    def confirm_all(self, height=None):
        h = height or self.tip + 1
        self.tip = max(self.tip, h)
        for t, (tx, hh) in list(self.txs.items()):
            if hh <= 0:
                self.txs[t] = (tx, h)

    def history(self, sh):
        out = []
        for txid, (tx, h) in self.txs.items():
            hit = any(scripthash(o.script_pubkey.data) == sh for o in tx.vout)
            for i in tx.vin:
                prev = self.txs.get(i.txid.hex())
                if prev and i.vout < len(prev[0].vout) and \
                        scripthash(prev[0].vout[i.vout].script_pubkey.data) == sh:
                    hit = True
            if hit:
                out.append({"tx_hash": txid, "height": h})
        return out

    def fee(self, tx):
        ins = sum(self.txs[i.txid.hex()][0].vout[i.vout].value for i in tx.vin)
        return ins - sum(o.value for o in tx.vout)

    def broadcast(self, hx):
        tx = Transaction.from_string(hx)
        txid = tx.txid().hex()
        spks, vals = [], []
        for i in tx.vin:
            prev = self.txs.get(i.txid.hex())
            if not prev or i.vout >= len(prev[0].vout):
                raise ValueError("missing inputs")
            o = prev[0].vout[i.vout]
            spks.append(o.script_pubkey)
            vals.append(o.value)
        for n, i in enumerate(tx.vin):
            w = i.witness.items
            st = spks[n].script_type()
            if st == "p2wpkh":
                if len(w) != 2:
                    raise ValueError("bad witness")
                pub = ec.PublicKey.parse(w[1])
                if spks[n].data[2:] != hashlib.new("ripemd160", hashlib.sha256(w[1]).digest()).digest():
                    raise ValueError("wrong key")
                h = tx.sighash_segwit(n, p2pkh(pub), vals[n], w[0][-1])
                if not pub.verify(ec.Signature.parse(w[0][:-1]), h):
                    raise ValueError("bad signature")
            elif st == "p2tr":
                if len(w) != 1 or len(w[0]) not in (64, 65):
                    raise ValueError("bad witness")
                ht = w[0][64] if len(w[0]) == 65 else 0
                h = tx.sighash_taproot(n, spks, vals, ht)
                if not ec.PublicKey.from_xonly(spks[n].data[2:]).schnorr_verify(ec.SchnorrSig.parse(w[0][:64]), h):
                    raise ValueError("bad signature")
            else:
                raise ValueError("unknown script")
        # double spends: replace an unconfirmed one if it pays more (BIP125, roughly)
        mine = {(i.txid.hex(), i.vout) for i in tx.vin}
        for other, (otx, h) in list(self.txs.items()):
            if other == txid:
                continue
            if mine & {(i.txid.hex(), i.vout) for i in otx.vin}:
                if h > 0:
                    raise ValueError("txn-mempool-conflict: already spent")
                if self.fee(tx) <= self.fee(otx) or not any(i.sequence < 0xFFFFFFFE for i in otx.vin):
                    raise ValueError("insufficient fee to replace")
                del self.txs[other]
        self.txs[txid] = (tx, 0)
        self.broadcasts.append(tx)
        return txid

    def call(self, method, params):
        with self.lock:
            if method == "server.version":
                return ["fake electrum", "1.4"]
            if method == "blockchain.headers.subscribe":
                return {"height": self.tip, "hex": "00" * 80}
            if method == "blockchain.scripthash.get_history":
                return self.history(params[0])
            if method == "blockchain.transaction.get":
                return self.txs[params[0]][0].serialize().hex()
            if method == "blockchain.block.header":
                h = params[0]
                ts = 1700000000 + h * 600
                return ("00" * 68) + ts.to_bytes(4, "little").hex() + "00" * 8
            if method == "blockchain.estimatefee":
                return {1: 0.00012, 3: 0.00005, 6: 0.00002}.get(params[0], 0.00001)
            if method == "blockchain.transaction.broadcast":
                return self.broadcast(params[0])
            raise ValueError(f"unknown method {method}")


class _Handler(socketserver.StreamRequestHandler):
    def handle(self):
        chain = self.server.chain
        for line in self.rfile:
            try:
                req = json.loads(line)
            except ValueError:
                return
            try:
                res = {"jsonrpc": "2.0", "id": req["id"], "result": chain.call(req["method"], req["params"])}
            except Exception as e:  # noqa: BLE001
                res = {"jsonrpc": "2.0", "id": req["id"], "error": {"code": 1, "message": str(e)}}
            self.wfile.write(json.dumps(res).encode() + b"\n")
            self.wfile.flush()


class _Server(socketserver.ThreadingMixIn, socketserver.TCPServer):
    allow_reuse_address = True
    daemon_threads = True


def make_certs(d, host="localhost"):
    """a CA and a server certificate for host, signed by it (PEM files)"""
    import datetime
    from cryptography import x509
    from cryptography.hazmat.primitives import hashes, serialization
    from cryptography.hazmat.primitives.asymmetric import ec as cec
    from cryptography.x509.oid import NameOID
    now = datetime.datetime.now(datetime.timezone.utc)
    ca_key = cec.generate_private_key(cec.SECP256R1())
    ca_name = x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, "Test CA")])
    ca = (x509.CertificateBuilder().subject_name(ca_name).issuer_name(ca_name)
          .public_key(ca_key.public_key()).serial_number(1)
          .not_valid_before(now - datetime.timedelta(days=1)).not_valid_after(now + datetime.timedelta(days=30))
          .add_extension(x509.BasicConstraints(ca=True, path_length=None), critical=True)
          .sign(ca_key, hashes.SHA256()))
    key = cec.generate_private_key(cec.SECP256R1())
    cert = (x509.CertificateBuilder().subject_name(x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, host)]))
            .issuer_name(ca_name).public_key(key.public_key()).serial_number(2)
            .not_valid_before(now - datetime.timedelta(days=1)).not_valid_after(now + datetime.timedelta(days=30))
            .add_extension(x509.SubjectAlternativeName([x509.DNSName(host)]), critical=False)
            .sign(ca_key, hashes.SHA256()))
    paths = {k: os.path.join(d, k + ".pem") for k in ("ca", "cert", "key")}
    open(paths["ca"], "wb").write(ca.public_bytes(serialization.Encoding.PEM))
    open(paths["cert"], "wb").write(cert.public_bytes(serialization.Encoding.PEM))
    open(paths["key"], "wb").write(key.private_bytes(serialization.Encoding.PEM,
                                                     serialization.PrivateFormat.TraditionalOpenSSL,
                                                     serialization.NoEncryption()))
    return paths


def serve(chain, tls=False, host="localhost"):
    """start a server in a thread; returns (server, port, certs or None)"""
    srv = _Server(("127.0.0.1", 0), _Handler)
    srv.chain = chain
    certs = None
    if tls:
        certs = make_certs(tempfile.mkdtemp(prefix="icca-"), host)
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        ctx.load_cert_chain(certs["cert"], certs["key"])
        ctx.maximum_version = ssl.TLSVersion.TLSv1_2
        srv.socket = ctx.wrap_socket(srv.socket, server_side=True)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    return srv, srv.server_address[1], certs


def mdns_responder(names):
    """a multicast-DNS responder on 127.0.0.1 (a random UDP port) that answers
    A queries for names {"umbrel.local": "127.0.0.1"} straight back to the
    asker, as Avahi does for queries from an ordinary port (RFC 6762 6.7),
    the answer's name compressed to point at the question"""
    import socket
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.bind(("127.0.0.1", 0))
    asked = []

    def run():
        while True:
            q, who = sock.recvfrom(1500)
            i, labels = 12, []
            while q[i]:
                labels.append(q[i + 1:i + 1 + q[i]].decode())
                i += q[i] + 1
            name = ".".join(labels).lower()
            asked.append(name)
            if name not in names:
                continue                       # not ours: say nothing, like a real one
            ip = bytes(int(x) for x in names[name].split("."))
            head = b"\x00\x00\x84\x00\x00\x01\x00\x01\x00\x00\x00\x00"
            question = q[12:i + 5]
            answer = b"\xc0\x0c" + b"\x00\x01\x80\x01" + (120).to_bytes(4, "big") + b"\x00\x04" + ip
            sock.sendto(head + question + answer, who)

    threading.Thread(target=run, daemon=True).start()
    return sock.getsockname()[1], asked
