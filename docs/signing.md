# 3DO RSA Signing

## Overview

3DO discs use RSA-512 digital signatures to verify the authenticity and integrity of disc contents. This document describes the signing algorithm, key structure, and verification process.
The implementation here is aligned with Portfolio OS sources, primarily
`portfolio_os/src/dipir/cdipir.c` for boot/verification flow and
`portfolio_os/src/dipir/rsadipir.c` for CD boot payload obfuscation handling.

## RSA Parameters

| Parameter | Value |
|-----------|-------|
| Algorithm | RSA |
| Key Size | 512 bits |
| Signature Size | 64 bytes |
| Hash Algorithm | MD5 |
| Public Exponent (e) | 65537 (0x10001) |

## Signature Types

### rsa512_sig_t
```c
typedef unsigned char rsa512_sig_t[64];  // 512 bits = 64 bytes
```

## Keys

### Key Names

| Name | Constant | Description |
|------|----------|-------------|
| `"3do"` | `TDO_KEY_3DO` | 3DO system key |
| `"app"` | `TDO_KEY_APP` | Application/publisher key |
| `"arcade1"` | `TDO_KEY_ARCADE1` | American Laser Games arcade key 1 |
| `"arcade2"` | `TDO_KEY_ARCADE2` | American Laser Games arcade key 2 |

### RSA Key Components

Each key has three components:
- **n**: Modulus (public, 512 bits)
- **d**: Private exponent (secret, 512 bits)
- **e**: Public exponent (65537)

### 3DO Key (System Key)

**Modulus (n):**
```
B19462B00D8D6E1EC909AB385E06FE034BFD282E9FFDC584838C15F12593DD1E
3A8B5626F1B9D0ED0C384EF6C5D14512BD72DDB85B44080E0472C03D0AFC4C97
```

**Private Exponent (d):**
```
42F7CD9BCD109805BE150A60107D9C8F8BB9A5CCA78361588EEF665AF1ABE887
DBC2593D0868F364A93C8CB8CC6F4BCC6A3DE57E04B17AC52F2649939C453F61
```

### APP Key (Application Key)

**Modulus (n):**
```
BC0B199086C7F26CBC9D50F404944DB4789FCBFCF7AD8DBC2120898ABEAAF311
EEA20229035608841FA41073ABBD5D37500C60B53BFB46605740381B72C9DB71
```

**Private Exponent (d):**
```
18B2207E61A51ACA7B0EF215CA102C105A9329F824130FFD38208CCFC2F0B291
5B8AD1E7772334381737D232B183C869C34940BC8769C97E18D7B0E78C492991
```

### Arcade Keys (American Laser Games)

The ALG arcade BIOS (used in titles such as *Shootout at Old Tucson*) verifies
discs with its own key pair instead of the retail 3DO/APP keys. The system
components (OS, misc code, and both boot-code signatures) and the BannerScreen
are signed with these in place of the retail equivalents. Key 1 signs the
cross-application signature and the BannerScreen; key 2 signs the system
components and boot code.

**Key 1 Modulus (n):**
```
AD287D637758301F0F8870D580D8EA8E9F341DEF627EB2667773C8232065F915
102F92DBADDD0A606CF01E0D04A49DA029AC06918800EDFF08C187D2B2E8EBB9
```

**Key 1 Private Exponent (d):**
```
2FA34A0BC9539BB98FDE6B9C715C3BFB8CD51BBF360BC12CEB8410F588FE44EE
1053382120C8B9F22A073BE8DC784886B23B6B212E58A590B439B47F7C73D5E1
```

**Key 2 Modulus (n):**
```
B87C524A7D0A0739B48DC4713FF3DCBF6CC0015DD4F35859FAB3BDE4C6594DE67
5C161D7C32DF25F426F8ADC60F07853EAAC8F59BE969B9EB69B51B80764590B
```

**Key 2 Private Exponent (d):**
```
0D8E953D8412C89524FF86000C830F25C2081A119B2486C995F2BF71A061CFA7
8FCDF8A4D85A7C48485F10A4492D6A714FE5AE453B5330C5D1723C7ECD0B5481
```

Note: the key 2 private exponent above is recovered from its prime factors; the
value published on 3dodev.com does not satisfy `d*e ≡ 1 (mod φ(n))`.

## Message Formatting

Before signing, the MD5 digest is formatted into a PKCS#1 v1.5 compatible message.

### Message Prefix
```
1ffffffffffffffffffffffffffffffffffffffffffffffffffffff003020300c06082a864886f70d020505000410
```

This 70-character hex string (35 bytes) is prepended to the MD5 digest.

### Full Message Construction
```
message = prefix || MD5_digest_hex
```

**Example:**
```
Prefix:  1ffffffffffffffffffffffffffffffffffffffffffffffffffffff003020300c06082a864886f70d020505000410
MD5:     93A6D77F3DC4DF73D7F819598DE97DDB
Message: 1ffffffffffffffffffffffffffffffffffffffffffffffffffffff003020300c06082a864886f70d02050500041093A6D77F3DC4DF73D7F819598DE97DDB
```

### Prefix Breakdown

| Bytes | Value | Meaning |
|-------|-------|---------|
| 1 | `0x1F` | PKCS#1 block type 1 (signature) |
| 15 | `FF...FF` | Padding bytes |
| 1 | `0x00` | Separator |
| 2 | `0x30 0x20` | SEQUENCE (32 bytes) |
| 2 | `0x30 0x0C` | Nested SEQUENCE (12 bytes) |
| 2 | `0x06 0x08` | OID tag (8 bytes) |
| 8 | `2A864886F70D0205` | MD5 OID (1.2.840.113549.2.5) |
| 2 | `0x05 0x00` | NULL |
| 2 | `0x04 0x10` | OCTET STRING (16 bytes) |
| 16 | MD5 digest | The actual hash |

## Signing Algorithm

### RSA Signature Generation

```
signature = m^d mod n
```

Where:
- `m` = formatted message (as big integer)
- `d` = private exponent
- `n` = modulus

### Implementation

```c
void tdo_rsa_sign(const char *key_name, 
                  const md5_digest_t digest, 
                  rsa512_sig_t signature) {
    // Get key components
    BIGD n = get_modulus(key_name);      // n
    BIGD d = get_private_exponent(key_name);  // d
    BIGD m = format_message(digest);     // m = prefix || digest
    
    // Compute signature: s = m^d mod n
    BIGD s = bdNew();
    bdModExp(s, m, d, n);  // s = m^d mod n
    
    // Convert to bytes
    bdConvToOctets(s, signature, 64);
    
    // Cleanup
    bdFree(&s);
    bdFree(&m);
    bdFree(&d);
    bdFree(&n);
}
```

## Signed Components

### Components Signed with APP Key

| Component | Data Signed | Signature Location |
|-----------|-------------|-------------------|
| DiscLabel + ROMTags + BootCode | Concatenated data | After ROM tags |
| BannerScreen | Image data | End of file |

`RSA_SIGNATURE_BLOCK` is not an additional signed component in current 3dt
output. 3dt emits a disabled application-digest placeholder, described below.

### Components Signed with 3DO Key

| Component | Data Signed | Signature Location |
|-----------|-------------|-------------------|
| OS Code | `system/kernel/os_code` | End of file |
| Misc Code | `system/kernel/misc_code` | End of file |
| Boot Code (inner decrypted payload) | Post-decryption inner boot code | End of encrypted `boot_code` file |

### Ordinary Signed AIF Loadables

Portfolio authenticates signed AIF tasks and demand-loaded modules separately
from the disc envelope. Their preparation normally belongs to `modbin`.

During a signing operation 3dt re-signs, in place, the existing 64-byte
signature slot of every AIF executable that already carries one, using the key
set selected for the disc (`--arcade` for the ALG arcade keys, otherwise the
retail keys). The user-app key is chosen by the AIF's `USERAPP` flag, matching
`modbin`. AIFs without a signature slot, or with unsupported signature
metadata, are left byte-for-byte untouched: 3dt never appends a signature,
grows a file, or changes a directory record's allocation. The arcade BIOS
verifies AIFs that carry a signature and skips unsigned ones, so in-place
replacement of existing slots is sufficient for conversion.

3dt does not warn about unsigned AIFs. When an AIF declares a signature that
cannot be used under the selected key set it warns that the signature is
invalid; these warnings do not modify the AIF or fail disc signing.

## Signature Verification

### Verification Algorithm

```
m' = s^e mod n
```

Where:
- `s` = signature (as big integer)
- `e` = public exponent (65537)
- `n` = modulus

The result `m'` should match the formatted message.

### Implementation

```c
bool verify_signature(const char *key_name,
                      const md5_digest_t digest,
                      const rsa512_sig_t signature) {
    // Get public key components
    BIGD n = get_modulus(key_name);
    BIGD e = bdNew(); bdConvFromHex(e, "10001");
    
    // Convert signature to big integer
    BIGD s = bdNew(); bdConvFromOctets(s, signature, 64);
    
    // Compute: m' = s^e mod n
    BIGD m_prime = bdNew();
    bdModExp(m_prime, s, e, n);
    
    // Compute expected message
    BIGD m_expected = format_message(digest);
    
    // Compare
    bool valid = (bdCompare(m_prime, m_expected) == 0);
    
    // Cleanup
    bdFree(&m_expected);
    bdFree(&m_prime);
    bdFree(&s);
    bdFree(&e);
    bdFree(&n);
    
    return valid;
}
```

## Signing a Disc

### Process Overview

1. **Update disc label**
   - Set `volume_block_count` to new total blocks

2. **Add 3dt mark** (optional)
   - Write signature marker at offset 0x100

3. **Ensure the application-digest placeholder exists**
   - Keep a root `signatures` directory record
   - Use logical byte length zero and at least one valid allocated avatar block

4. **Generate and write ROM tags**
   - Create ROMTag for each special file
   - Emit `RSA_SIGNATURE_BLOCK` with `size = 0` and `type_specific = 0`
   - Optionally emit `RSA_BILLSTUFF`
   - Write terminator
   - Validate all required files exist

5. **Sign system components with the 3DO key**
   - Sign OS and misc-code component payloads
   - Decrypt boot_code, sign its inner payload, and write the signature back to
     the encrypted filesystem file

6. **Inspect ordinary AIF loadables**
   - Preserve every ordinary AIF byte-for-byte
   - Warn about unsigned, development-signed, invalid, or unsupported AIFs
   - Leave any correction to `modbin`

7. **Sign BannerScreen**
   - Read bannerscreen data
   - Compute MD5
   - Sign with APP key
   - Append signature

8. **Sign DiscLabel + ROMTags + BootCode**
   - Concatenate: DiscLabel + ROMTags + boot_code (encrypted outer payload)
   - Compute MD5
   - Sign with APP key
   - Write signature after ROM tags

No 32KB image padding or image-wide block-digest generation is part of the
current 3dt signing flow.

### Current `signatures` Placeholder

Portfolio's `CheckAppDigest()` requires an `RSA_SIGNATURE_BLOCK` ROMTag, even
when application block-digest checking is disabled. 3dt therefore keeps the
minimum structural contract:

- root filesystem record named `signatures`
- `byte_count = 0`
- one allocated filesystem block for images built or compacted by 3dt
- a valid avatar pointing to that block
- `RSA_SIGNATURE_BLOCK.size = 0`
- `RSA_SIGNATURE_BLOCK.type_specific = 0`

The zero check count causes Portfolio to return success before reading or
RSA-checking a digest-table payload. The allocated block is a filesystem/layout
requirement, not signature data.

### Historical Signatures File Format

Some authentic retail images use a nonzero `RSA_SIGNATURE_BLOCK` and store the
older image-wide digest table below. This format is retained here for analysis
of those images; 3dt does not generate, update, or verify it.

```
+------------------+
| MD5 Digest 1     | 16 bytes
| MD5 Digest 2     | 16 bytes
| ...              |
| MD5 Digest N     | 16 bytes
+------------------+
| RSA Signature    | 64 bytes
+------------------+
```

### Digest Count Calculation

For the historical nonzero format only:

```c
uint64_t num_digests = (volume_block_count * volume_block_size) / 32768;
```

Each digest covers 32KB (16 blocks of 2048 bytes):
- Physical block size: 2048 bytes
- Logical block size: 32768 bytes (16 physical blocks)
- Each MD5 covers one 32KB logical block

### BannerScreen Sizes

| Type | Size (bytes) | With Signature |
|------|--------------|----------------|
| NTSC | 153,624 | 153,688 |
| PAL | 202,752 | 202,816 |

Calculation:
- NTSC: (320 × 240 × 2) + 24 = 153,624
- PAL: (352 × 288 × 2) + 24 = 202,752

## MD5 Implementation

### MD5 Digest Structure

```c
typedef uint8_t md5_digest_t[16];
```

### MD5 API

```c
void md5_init(md5_ctx_t *ctx);
void md5_update(md5_ctx_t *ctx, const void *data, size_t size);
void md5_finalize(md5_ctx_t *ctx, md5_digest_t digest);
void md5_calc(const void *data, size_t size, md5_digest_t digest);
```

### Example: Computing File MD5

```c
void compute_file_md5(DevStream &stream, uint64_t block, 
                      uint64_t size, md5_digest_t digest) {
    std::vector<char> data;
    stream.read_data_bytes_from_block(data, block, size);
    md5_calc(data.data(), data.size(), digest);
}
```

## Cross-Application Signature

The "cross-app" signature is stored immediately after the ROM tags:

```c
void get_cross_app_sig(DevStream &stream, rsa512_sig_t sig) {
    stream.data_block_seek(stream.romtags_block());
    stream.data_byte_skip(stream.romtags_size_in_bytes());
    stream.read((char*)sig, 64);
}
```

This signature covers:
1. DiscLabel (132 bytes)
2. All ROM tags (24 bytes each + terminator)
3. Boot code (from RSA_NEWKNEWNEWGNUBOOT)

## Signature Validation During Boot

The 3DO boot process:

1. **Read DiscLabel** - Find and validate disc label
2. **Read ROM Tags** - Locate special components
3. **Verify cross-app signature** - Validates DiscLabel + ROMTags + boot_code
4. **Load boot_code** - Verify with 3DO key signature
5. **Load OS** - Verify with 3DO key signature
6. **Check application-digest policy** - Require `RSA_SIGNATURE_BLOCK`; a zero
   `type_specific` count succeeds before reading a digest payload
7. **Boot application**

This sequence follows the Portfolio OS `cdipir` flow in
`portfolio_os/src/dipir/cdipir.c`.

### Application-Digest Checking

The `type_specific` field in `RSA_SIGNATURE_BLOCK` historically controls how
many image-block digests Portfolio spot-checks. The ROMTag itself is mandatory:
if it is absent, `CheckAppDigest()` rejects the disc. A value of zero, however,
returns success before Portfolio reads, hashes, or RSA-checks the associated
file.

3dt always emits `type_specific = 0`, `size = 0`, and the zero-length
`signatures` placeholder described above. It neither generates nor validates a
nonzero digest table. This is why there is no digest-count setting in `pack`,
`repack`, or `sign`, and no digest-table toggle in `verify`.

For interpreting historical retail tags only:

- `MAX_DIGEST_CHECKS` is 128
- 15 is the conventional default count
- 0 disables checking
- 1 selects the default count
- values at or above 128 are capped to 127

## Security Notes

### Key Security

- The **private exponent (d)** must be kept secret
- The **modulus (n)** and **public exponent (e)** can be public
- Keys are 512-bit RSA, which is considered weak by modern standards
- 3DO uses fixed, known keys for retail discs

### Signature Storage

- Signatures are appended to the end of signed data
- File signatures replace any existing signature
- The cross-app signature is stored at a fixed location

### Known Boot Code MD5

The standard 3DO boot code has a known MD5:
```c
md5_digest_t MD5_DIGEST_BOOT_CODE = {
    0x93, 0xA6, 0xD7, 0x7F, 0x3D, 0xC4, 0xDF, 0x73,
    0xD7, 0xF8, 0x19, 0x59, 0x8D, 0xE9, 0x7D, 0xDB
};
```

Size: 5996 bytes (some tools incorrectly pad to 8192 bytes).
