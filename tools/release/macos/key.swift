import CryptoKit
import Foundation

// Never pass secret key material on the command line or write to the keychain.
guard let line = readLine(), let seed = Data(base64Encoded: line) else { exit(1) }
let key = try Curve25519.Signing.PrivateKey(rawRepresentation: seed)
print(key.publicKey.rawRepresentation.base64EncodedString())
