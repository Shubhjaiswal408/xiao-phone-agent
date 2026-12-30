"""Makes this board's own adb key: phone_agent/key.h for the firmware and test/xiao_*.pem. Keeps an existing key.

Needs: pip install cryptography
"""
import base64
import datetime
from pathlib import Path

from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization as s
from cryptography.hazmat.primitives.asymmetric import rsa
from cryptography.x509.oid import NameOID

here = Path(__file__).resolve().parent
key_file, cert_file = here / "test/xiao_key.pem", here / "test/xiao_cert.pem"
if not key_file.exists():
    key = rsa.generate_private_key(65537, 2048)
    name = x509.Name([x509.NameAttribute(NameOID.COUNTRY_NAME, "US"), x509.NameAttribute(NameOID.ORGANIZATION_NAME, "Android"),
                      x509.NameAttribute(NameOID.COMMON_NAME, "Adb")])
    now = datetime.datetime.now(datetime.timezone.utc)
    cert = (x509.CertificateBuilder().subject_name(name).issuer_name(name).public_key(key.public_key())
            .serial_number(x509.random_serial_number()).not_valid_before(now - datetime.timedelta(days=1))
            .not_valid_after(now + datetime.timedelta(days=3650))
            .add_extension(x509.BasicConstraints(ca=True, path_length=None), critical=True).sign(key, hashes.SHA256()))
    key_file.write_bytes(key.private_bytes(s.Encoding.PEM, s.PrivateFormat.PKCS8, s.NoEncryption()))
    cert_file.write_bytes(cert.public_bytes(s.Encoding.PEM))
key = s.load_pem_private_key(key_file.read_bytes(), None)
cert = x509.load_pem_x509_certificate(cert_file.read_bytes())
c_array = lambda name, der: f"static const unsigned char {name}[] = {{{','.join(map(str, der))}}};\n"
n, le = key.public_key().public_numbers().n, lambda v, size: v.to_bytes(size, "little")
public = base64.b64encode(le(64, 4) + le(-pow(n, -1, 2**32) % 2**32, 4) + le(n, 256) + le(2**4096 % n, 256) + le(65537, 4))
(here / "phone_agent/key.h").write_text(
    "#pragma once\n// Secret: whoever has this can control phones that allowed it.\n"
    + c_array("ADB_CERT", cert.public_bytes(s.Encoding.DER))
    + c_array("ADB_KEY", key.private_bytes(s.Encoding.DER, s.PrivateFormat.TraditionalOpenSSL, s.NoEncryption()))
    + f'static const char ADB_PUBLIC[] = "{public.decode()} phone-agent@xiao";\n')
print("phone_agent/key.h written")
