#define _DARWIN_C_SOURCE
#define _DEFAULT_SOURCE
#include "hooklib.h"
#include <dirent.h>
#include <pthread.h>
#include <stdatomic.h>
#include <time.h>

static const char *const unlock_hint =
    "If the user wants it, ask them to request docs work (for example \"update the ADR\" or \"fix the comments\"); that opens the lock for the session. If you are a subagent or running unattended without user chat, put the proposed Markdown or comment text in your reply instead of waiting for approval.";

static const char *const keep_hint =
    "Put doc text in your reply (subagents too). The lock opens when the user asks for docs work, such as \"fix the comments\".";

#define NO_FSMONITOR "core.fsmonitor=false"

static Buf g_deny;
static bool g_edit = false;
static bool g_claude = false;
static bool g_comments = false;

static const uint32_t word_ranges[][2] = {
  {0x000aau, 0x000aau}, {0x000b5u, 0x000b5u}, {0x000bau, 0x000bau}, {0x000c0u, 0x000d6u},
  {0x000d8u, 0x000f6u}, {0x000f8u, 0x002c1u}, {0x002c6u, 0x002d1u}, {0x002e0u, 0x002e4u},
  {0x002ecu, 0x002ecu}, {0x002eeu, 0x002eeu}, {0x00300u, 0x00374u}, {0x00376u, 0x00377u},
  {0x0037au, 0x0037du}, {0x0037fu, 0x0037fu}, {0x00386u, 0x00386u}, {0x00388u, 0x0038au},
  {0x0038cu, 0x0038cu}, {0x0038eu, 0x003a1u}, {0x003a3u, 0x003f5u}, {0x003f7u, 0x00481u},
  {0x00483u, 0x0052fu}, {0x00531u, 0x00556u}, {0x00559u, 0x00559u}, {0x00560u, 0x00588u},
  {0x00591u, 0x005bdu}, {0x005bfu, 0x005bfu}, {0x005c1u, 0x005c2u}, {0x005c4u, 0x005c5u},
  {0x005c7u, 0x005c7u}, {0x005d0u, 0x005eau}, {0x005efu, 0x005f2u}, {0x00610u, 0x0061au},
  {0x00620u, 0x00669u}, {0x0066eu, 0x006d3u}, {0x006d5u, 0x006dcu}, {0x006dfu, 0x006e8u},
  {0x006eau, 0x006fcu}, {0x006ffu, 0x006ffu}, {0x00710u, 0x0074au}, {0x0074du, 0x007b1u},
  {0x007c0u, 0x007f5u}, {0x007fau, 0x007fau}, {0x007fdu, 0x007fdu}, {0x00800u, 0x0082du},
  {0x00840u, 0x0085bu}, {0x00860u, 0x0086au}, {0x00870u, 0x00887u}, {0x00889u, 0x0088eu},
  {0x00898u, 0x008e1u}, {0x008e3u, 0x00963u}, {0x00966u, 0x0096fu}, {0x00971u, 0x00983u},
  {0x00985u, 0x0098cu}, {0x0098fu, 0x00990u}, {0x00993u, 0x009a8u}, {0x009aau, 0x009b0u},
  {0x009b2u, 0x009b2u}, {0x009b6u, 0x009b9u}, {0x009bcu, 0x009c4u}, {0x009c7u, 0x009c8u},
  {0x009cbu, 0x009ceu}, {0x009d7u, 0x009d7u}, {0x009dcu, 0x009ddu}, {0x009dfu, 0x009e3u},
  {0x009e6u, 0x009f1u}, {0x009fcu, 0x009fcu}, {0x009feu, 0x009feu}, {0x00a01u, 0x00a03u},
  {0x00a05u, 0x00a0au}, {0x00a0fu, 0x00a10u}, {0x00a13u, 0x00a28u}, {0x00a2au, 0x00a30u},
  {0x00a32u, 0x00a33u}, {0x00a35u, 0x00a36u}, {0x00a38u, 0x00a39u}, {0x00a3cu, 0x00a3cu},
  {0x00a3eu, 0x00a42u}, {0x00a47u, 0x00a48u}, {0x00a4bu, 0x00a4du}, {0x00a51u, 0x00a51u},
  {0x00a59u, 0x00a5cu}, {0x00a5eu, 0x00a5eu}, {0x00a66u, 0x00a75u}, {0x00a81u, 0x00a83u},
  {0x00a85u, 0x00a8du}, {0x00a8fu, 0x00a91u}, {0x00a93u, 0x00aa8u}, {0x00aaau, 0x00ab0u},
  {0x00ab2u, 0x00ab3u}, {0x00ab5u, 0x00ab9u}, {0x00abcu, 0x00ac5u}, {0x00ac7u, 0x00ac9u},
  {0x00acbu, 0x00acdu}, {0x00ad0u, 0x00ad0u}, {0x00ae0u, 0x00ae3u}, {0x00ae6u, 0x00aefu},
  {0x00af9u, 0x00affu}, {0x00b01u, 0x00b03u}, {0x00b05u, 0x00b0cu}, {0x00b0fu, 0x00b10u},
  {0x00b13u, 0x00b28u}, {0x00b2au, 0x00b30u}, {0x00b32u, 0x00b33u}, {0x00b35u, 0x00b39u},
  {0x00b3cu, 0x00b44u}, {0x00b47u, 0x00b48u}, {0x00b4bu, 0x00b4du}, {0x00b55u, 0x00b57u},
  {0x00b5cu, 0x00b5du}, {0x00b5fu, 0x00b63u}, {0x00b66u, 0x00b6fu}, {0x00b71u, 0x00b71u},
  {0x00b82u, 0x00b83u}, {0x00b85u, 0x00b8au}, {0x00b8eu, 0x00b90u}, {0x00b92u, 0x00b95u},
  {0x00b99u, 0x00b9au}, {0x00b9cu, 0x00b9cu}, {0x00b9eu, 0x00b9fu}, {0x00ba3u, 0x00ba4u},
  {0x00ba8u, 0x00baau}, {0x00baeu, 0x00bb9u}, {0x00bbeu, 0x00bc2u}, {0x00bc6u, 0x00bc8u},
  {0x00bcau, 0x00bcdu}, {0x00bd0u, 0x00bd0u}, {0x00bd7u, 0x00bd7u}, {0x00be6u, 0x00befu},
  {0x00c00u, 0x00c0cu}, {0x00c0eu, 0x00c10u}, {0x00c12u, 0x00c28u}, {0x00c2au, 0x00c39u},
  {0x00c3cu, 0x00c44u}, {0x00c46u, 0x00c48u}, {0x00c4au, 0x00c4du}, {0x00c55u, 0x00c56u},
  {0x00c58u, 0x00c5au}, {0x00c5du, 0x00c5du}, {0x00c60u, 0x00c63u}, {0x00c66u, 0x00c6fu},
  {0x00c80u, 0x00c83u}, {0x00c85u, 0x00c8cu}, {0x00c8eu, 0x00c90u}, {0x00c92u, 0x00ca8u},
  {0x00caau, 0x00cb3u}, {0x00cb5u, 0x00cb9u}, {0x00cbcu, 0x00cc4u}, {0x00cc6u, 0x00cc8u},
  {0x00ccau, 0x00ccdu}, {0x00cd5u, 0x00cd6u}, {0x00cddu, 0x00cdeu}, {0x00ce0u, 0x00ce3u},
  {0x00ce6u, 0x00cefu}, {0x00cf1u, 0x00cf3u}, {0x00d00u, 0x00d0cu}, {0x00d0eu, 0x00d10u},
  {0x00d12u, 0x00d44u}, {0x00d46u, 0x00d48u}, {0x00d4au, 0x00d4eu}, {0x00d54u, 0x00d57u},
  {0x00d5fu, 0x00d63u}, {0x00d66u, 0x00d6fu}, {0x00d7au, 0x00d7fu}, {0x00d81u, 0x00d83u},
  {0x00d85u, 0x00d96u}, {0x00d9au, 0x00db1u}, {0x00db3u, 0x00dbbu}, {0x00dbdu, 0x00dbdu},
  {0x00dc0u, 0x00dc6u}, {0x00dcau, 0x00dcau}, {0x00dcfu, 0x00dd4u}, {0x00dd6u, 0x00dd6u},
  {0x00dd8u, 0x00ddfu}, {0x00de6u, 0x00defu}, {0x00df2u, 0x00df3u}, {0x00e01u, 0x00e3au},
  {0x00e40u, 0x00e4eu}, {0x00e50u, 0x00e59u}, {0x00e81u, 0x00e82u}, {0x00e84u, 0x00e84u},
  {0x00e86u, 0x00e8au}, {0x00e8cu, 0x00ea3u}, {0x00ea5u, 0x00ea5u}, {0x00ea7u, 0x00ebdu},
  {0x00ec0u, 0x00ec4u}, {0x00ec6u, 0x00ec6u}, {0x00ec8u, 0x00eceu}, {0x00ed0u, 0x00ed9u},
  {0x00edcu, 0x00edfu}, {0x00f00u, 0x00f00u}, {0x00f18u, 0x00f19u}, {0x00f20u, 0x00f29u},
  {0x00f35u, 0x00f35u}, {0x00f37u, 0x00f37u}, {0x00f39u, 0x00f39u}, {0x00f3eu, 0x00f47u},
  {0x00f49u, 0x00f6cu}, {0x00f71u, 0x00f84u}, {0x00f86u, 0x00f97u}, {0x00f99u, 0x00fbcu},
  {0x00fc6u, 0x00fc6u}, {0x01000u, 0x01049u}, {0x01050u, 0x0109du}, {0x010a0u, 0x010c5u},
  {0x010c7u, 0x010c7u}, {0x010cdu, 0x010cdu}, {0x010d0u, 0x010fau}, {0x010fcu, 0x01248u},
  {0x0124au, 0x0124du}, {0x01250u, 0x01256u}, {0x01258u, 0x01258u}, {0x0125au, 0x0125du},
  {0x01260u, 0x01288u}, {0x0128au, 0x0128du}, {0x01290u, 0x012b0u}, {0x012b2u, 0x012b5u},
  {0x012b8u, 0x012beu}, {0x012c0u, 0x012c0u}, {0x012c2u, 0x012c5u}, {0x012c8u, 0x012d6u},
  {0x012d8u, 0x01310u}, {0x01312u, 0x01315u}, {0x01318u, 0x0135au}, {0x0135du, 0x0135fu},
  {0x01380u, 0x0138fu}, {0x013a0u, 0x013f5u}, {0x013f8u, 0x013fdu}, {0x01401u, 0x0166cu},
  {0x0166fu, 0x0167fu}, {0x01681u, 0x0169au}, {0x016a0u, 0x016eau}, {0x016f1u, 0x016f8u},
  {0x01700u, 0x01715u}, {0x0171fu, 0x01734u}, {0x01740u, 0x01753u}, {0x01760u, 0x0176cu},
  {0x0176eu, 0x01770u}, {0x01772u, 0x01773u}, {0x01780u, 0x017d3u}, {0x017d7u, 0x017d7u},
  {0x017dcu, 0x017ddu}, {0x017e0u, 0x017e9u}, {0x0180bu, 0x0180du}, {0x0180fu, 0x01819u},
  {0x01820u, 0x01878u}, {0x01880u, 0x018aau}, {0x018b0u, 0x018f5u}, {0x01900u, 0x0191eu},
  {0x01920u, 0x0192bu}, {0x01930u, 0x0193bu}, {0x01946u, 0x0196du}, {0x01970u, 0x01974u},
  {0x01980u, 0x019abu}, {0x019b0u, 0x019c9u}, {0x019d0u, 0x019d9u}, {0x01a00u, 0x01a1bu},
  {0x01a20u, 0x01a5eu}, {0x01a60u, 0x01a7cu}, {0x01a7fu, 0x01a89u}, {0x01a90u, 0x01a99u},
  {0x01aa7u, 0x01aa7u}, {0x01ab0u, 0x01aceu}, {0x01b00u, 0x01b4cu}, {0x01b50u, 0x01b59u},
  {0x01b6bu, 0x01b73u}, {0x01b80u, 0x01bf3u}, {0x01c00u, 0x01c37u}, {0x01c40u, 0x01c49u},
  {0x01c4du, 0x01c7du}, {0x01c80u, 0x01c88u}, {0x01c90u, 0x01cbau}, {0x01cbdu, 0x01cbfu},
  {0x01cd0u, 0x01cd2u}, {0x01cd4u, 0x01cfau}, {0x01d00u, 0x01f15u}, {0x01f18u, 0x01f1du},
  {0x01f20u, 0x01f45u}, {0x01f48u, 0x01f4du}, {0x01f50u, 0x01f57u}, {0x01f59u, 0x01f59u},
  {0x01f5bu, 0x01f5bu}, {0x01f5du, 0x01f5du}, {0x01f5fu, 0x01f7du}, {0x01f80u, 0x01fb4u},
  {0x01fb6u, 0x01fbcu}, {0x01fbeu, 0x01fbeu}, {0x01fc2u, 0x01fc4u}, {0x01fc6u, 0x01fccu},
  {0x01fd0u, 0x01fd3u}, {0x01fd6u, 0x01fdbu}, {0x01fe0u, 0x01fecu}, {0x01ff2u, 0x01ff4u},
  {0x01ff6u, 0x01ffcu}, {0x0203fu, 0x02040u}, {0x02054u, 0x02054u}, {0x02071u, 0x02071u},
  {0x0207fu, 0x0207fu}, {0x02090u, 0x0209cu}, {0x020d0u, 0x020f0u}, {0x02102u, 0x02102u},
  {0x02107u, 0x02107u}, {0x0210au, 0x02113u}, {0x02115u, 0x02115u}, {0x02119u, 0x0211du},
  {0x02124u, 0x02124u}, {0x02126u, 0x02126u}, {0x02128u, 0x02128u}, {0x0212au, 0x0212du},
  {0x0212fu, 0x02139u}, {0x0213cu, 0x0213fu}, {0x02145u, 0x02149u}, {0x0214eu, 0x0214eu},
  {0x02183u, 0x02184u}, {0x02c00u, 0x02ce4u}, {0x02cebu, 0x02cf3u}, {0x02d00u, 0x02d25u},
  {0x02d27u, 0x02d27u}, {0x02d2du, 0x02d2du}, {0x02d30u, 0x02d67u}, {0x02d6fu, 0x02d6fu},
  {0x02d7fu, 0x02d96u}, {0x02da0u, 0x02da6u}, {0x02da8u, 0x02daeu}, {0x02db0u, 0x02db6u},
  {0x02db8u, 0x02dbeu}, {0x02dc0u, 0x02dc6u}, {0x02dc8u, 0x02dceu}, {0x02dd0u, 0x02dd6u},
  {0x02dd8u, 0x02ddeu}, {0x02de0u, 0x02dffu}, {0x02e2fu, 0x02e2fu}, {0x03005u, 0x03006u},
  {0x0302au, 0x0302fu}, {0x03031u, 0x03035u}, {0x0303bu, 0x0303cu}, {0x03041u, 0x03096u},
  {0x03099u, 0x0309au}, {0x0309du, 0x0309fu}, {0x030a1u, 0x030fau}, {0x030fcu, 0x030ffu},
  {0x03105u, 0x0312fu}, {0x03131u, 0x0318eu}, {0x031a0u, 0x031bfu}, {0x031f0u, 0x031ffu},
  {0x03400u, 0x04dbfu}, {0x04e00u, 0x0a48cu}, {0x0a4d0u, 0x0a4fdu}, {0x0a500u, 0x0a60cu},
  {0x0a610u, 0x0a62bu}, {0x0a640u, 0x0a672u}, {0x0a674u, 0x0a67du}, {0x0a67fu, 0x0a6e5u},
  {0x0a6f0u, 0x0a6f1u}, {0x0a717u, 0x0a71fu}, {0x0a722u, 0x0a788u}, {0x0a78bu, 0x0a7cau},
  {0x0a7d0u, 0x0a7d1u}, {0x0a7d3u, 0x0a7d3u}, {0x0a7d5u, 0x0a7d9u}, {0x0a7f2u, 0x0a827u},
  {0x0a82cu, 0x0a82cu}, {0x0a840u, 0x0a873u}, {0x0a880u, 0x0a8c5u}, {0x0a8d0u, 0x0a8d9u},
  {0x0a8e0u, 0x0a8f7u}, {0x0a8fbu, 0x0a8fbu}, {0x0a8fdu, 0x0a92du}, {0x0a930u, 0x0a953u},
  {0x0a960u, 0x0a97cu}, {0x0a980u, 0x0a9c0u}, {0x0a9cfu, 0x0a9d9u}, {0x0a9e0u, 0x0a9feu},
  {0x0aa00u, 0x0aa36u}, {0x0aa40u, 0x0aa4du}, {0x0aa50u, 0x0aa59u}, {0x0aa60u, 0x0aa76u},
  {0x0aa7au, 0x0aac2u}, {0x0aadbu, 0x0aaddu}, {0x0aae0u, 0x0aaefu}, {0x0aaf2u, 0x0aaf6u},
  {0x0ab01u, 0x0ab06u}, {0x0ab09u, 0x0ab0eu}, {0x0ab11u, 0x0ab16u}, {0x0ab20u, 0x0ab26u},
  {0x0ab28u, 0x0ab2eu}, {0x0ab30u, 0x0ab5au}, {0x0ab5cu, 0x0ab69u}, {0x0ab70u, 0x0abeau},
  {0x0abecu, 0x0abedu}, {0x0abf0u, 0x0abf9u}, {0x0ac00u, 0x0d7a3u}, {0x0d7b0u, 0x0d7c6u},
  {0x0d7cbu, 0x0d7fbu}, {0x0f900u, 0x0fa6du}, {0x0fa70u, 0x0fad9u}, {0x0fb00u, 0x0fb06u},
  {0x0fb13u, 0x0fb17u}, {0x0fb1du, 0x0fb28u}, {0x0fb2au, 0x0fb36u}, {0x0fb38u, 0x0fb3cu},
  {0x0fb3eu, 0x0fb3eu}, {0x0fb40u, 0x0fb41u}, {0x0fb43u, 0x0fb44u}, {0x0fb46u, 0x0fbb1u},
  {0x0fbd3u, 0x0fd3du}, {0x0fd50u, 0x0fd8fu}, {0x0fd92u, 0x0fdc7u}, {0x0fdf0u, 0x0fdfbu},
  {0x0fe00u, 0x0fe0fu}, {0x0fe20u, 0x0fe2fu}, {0x0fe33u, 0x0fe34u}, {0x0fe4du, 0x0fe4fu},
  {0x0fe70u, 0x0fe74u}, {0x0fe76u, 0x0fefcu}, {0x0ff10u, 0x0ff19u}, {0x0ff21u, 0x0ff3au},
  {0x0ff3fu, 0x0ff3fu}, {0x0ff41u, 0x0ff5au}, {0x0ff66u, 0x0ffbeu}, {0x0ffc2u, 0x0ffc7u},
  {0x0ffcau, 0x0ffcfu}, {0x0ffd2u, 0x0ffd7u}, {0x0ffdau, 0x0ffdcu}, {0x10000u, 0x1000bu},
  {0x1000du, 0x10026u}, {0x10028u, 0x1003au}, {0x1003cu, 0x1003du}, {0x1003fu, 0x1004du},
  {0x10050u, 0x1005du}, {0x10080u, 0x100fau}, {0x101fdu, 0x101fdu}, {0x10280u, 0x1029cu},
  {0x102a0u, 0x102d0u}, {0x102e0u, 0x102e0u}, {0x10300u, 0x1031fu}, {0x1032du, 0x10340u},
  {0x10342u, 0x10349u}, {0x10350u, 0x1037au}, {0x10380u, 0x1039du}, {0x103a0u, 0x103c3u},
  {0x103c8u, 0x103cfu}, {0x10400u, 0x1049du}, {0x104a0u, 0x104a9u}, {0x104b0u, 0x104d3u},
  {0x104d8u, 0x104fbu}, {0x10500u, 0x10527u}, {0x10530u, 0x10563u}, {0x10570u, 0x1057au},
  {0x1057cu, 0x1058au}, {0x1058cu, 0x10592u}, {0x10594u, 0x10595u}, {0x10597u, 0x105a1u},
  {0x105a3u, 0x105b1u}, {0x105b3u, 0x105b9u}, {0x105bbu, 0x105bcu}, {0x10600u, 0x10736u},
  {0x10740u, 0x10755u}, {0x10760u, 0x10767u}, {0x10780u, 0x10785u}, {0x10787u, 0x107b0u},
  {0x107b2u, 0x107bau}, {0x10800u, 0x10805u}, {0x10808u, 0x10808u}, {0x1080au, 0x10835u},
  {0x10837u, 0x10838u}, {0x1083cu, 0x1083cu}, {0x1083fu, 0x10855u}, {0x10860u, 0x10876u},
  {0x10880u, 0x1089eu}, {0x108e0u, 0x108f2u}, {0x108f4u, 0x108f5u}, {0x10900u, 0x10915u},
  {0x10920u, 0x10939u}, {0x10980u, 0x109b7u}, {0x109beu, 0x109bfu}, {0x10a00u, 0x10a03u},
  {0x10a05u, 0x10a06u}, {0x10a0cu, 0x10a13u}, {0x10a15u, 0x10a17u}, {0x10a19u, 0x10a35u},
  {0x10a38u, 0x10a3au}, {0x10a3fu, 0x10a3fu}, {0x10a60u, 0x10a7cu}, {0x10a80u, 0x10a9cu},
  {0x10ac0u, 0x10ac7u}, {0x10ac9u, 0x10ae6u}, {0x10b00u, 0x10b35u}, {0x10b40u, 0x10b55u},
  {0x10b60u, 0x10b72u}, {0x10b80u, 0x10b91u}, {0x10c00u, 0x10c48u}, {0x10c80u, 0x10cb2u},
  {0x10cc0u, 0x10cf2u}, {0x10d00u, 0x10d27u}, {0x10d30u, 0x10d39u}, {0x10e80u, 0x10ea9u},
  {0x10eabu, 0x10eacu}, {0x10eb0u, 0x10eb1u}, {0x10efdu, 0x10f1cu}, {0x10f27u, 0x10f27u},
  {0x10f30u, 0x10f50u}, {0x10f70u, 0x10f85u}, {0x10fb0u, 0x10fc4u}, {0x10fe0u, 0x10ff6u},
  {0x11000u, 0x11046u}, {0x11066u, 0x11075u}, {0x1107fu, 0x110bau}, {0x110c2u, 0x110c2u},
  {0x110d0u, 0x110e8u}, {0x110f0u, 0x110f9u}, {0x11100u, 0x11134u}, {0x11136u, 0x1113fu},
  {0x11144u, 0x11147u}, {0x11150u, 0x11173u}, {0x11176u, 0x11176u}, {0x11180u, 0x111c4u},
  {0x111c9u, 0x111ccu}, {0x111ceu, 0x111dau}, {0x111dcu, 0x111dcu}, {0x11200u, 0x11211u},
  {0x11213u, 0x11237u}, {0x1123eu, 0x11241u}, {0x11280u, 0x11286u}, {0x11288u, 0x11288u},
  {0x1128au, 0x1128du}, {0x1128fu, 0x1129du}, {0x1129fu, 0x112a8u}, {0x112b0u, 0x112eau},
  {0x112f0u, 0x112f9u}, {0x11300u, 0x11303u}, {0x11305u, 0x1130cu}, {0x1130fu, 0x11310u},
  {0x11313u, 0x11328u}, {0x1132au, 0x11330u}, {0x11332u, 0x11333u}, {0x11335u, 0x11339u},
  {0x1133bu, 0x11344u}, {0x11347u, 0x11348u}, {0x1134bu, 0x1134du}, {0x11350u, 0x11350u},
  {0x11357u, 0x11357u}, {0x1135du, 0x11363u}, {0x11366u, 0x1136cu}, {0x11370u, 0x11374u},
  {0x11400u, 0x1144au}, {0x11450u, 0x11459u}, {0x1145eu, 0x11461u}, {0x11480u, 0x114c5u},
  {0x114c7u, 0x114c7u}, {0x114d0u, 0x114d9u}, {0x11580u, 0x115b5u}, {0x115b8u, 0x115c0u},
  {0x115d8u, 0x115ddu}, {0x11600u, 0x11640u}, {0x11644u, 0x11644u}, {0x11650u, 0x11659u},
  {0x11680u, 0x116b8u}, {0x116c0u, 0x116c9u}, {0x11700u, 0x1171au}, {0x1171du, 0x1172bu},
  {0x11730u, 0x11739u}, {0x11740u, 0x11746u}, {0x11800u, 0x1183au}, {0x118a0u, 0x118e9u},
  {0x118ffu, 0x11906u}, {0x11909u, 0x11909u}, {0x1190cu, 0x11913u}, {0x11915u, 0x11916u},
  {0x11918u, 0x11935u}, {0x11937u, 0x11938u}, {0x1193bu, 0x11943u}, {0x11950u, 0x11959u},
  {0x119a0u, 0x119a7u}, {0x119aau, 0x119d7u}, {0x119dau, 0x119e1u}, {0x119e3u, 0x119e4u},
  {0x11a00u, 0x11a3eu}, {0x11a47u, 0x11a47u}, {0x11a50u, 0x11a99u}, {0x11a9du, 0x11a9du},
  {0x11ab0u, 0x11af8u}, {0x11c00u, 0x11c08u}, {0x11c0au, 0x11c36u}, {0x11c38u, 0x11c40u},
  {0x11c50u, 0x11c59u}, {0x11c72u, 0x11c8fu}, {0x11c92u, 0x11ca7u}, {0x11ca9u, 0x11cb6u},
  {0x11d00u, 0x11d06u}, {0x11d08u, 0x11d09u}, {0x11d0bu, 0x11d36u}, {0x11d3au, 0x11d3au},
  {0x11d3cu, 0x11d3du}, {0x11d3fu, 0x11d47u}, {0x11d50u, 0x11d59u}, {0x11d60u, 0x11d65u},
  {0x11d67u, 0x11d68u}, {0x11d6au, 0x11d8eu}, {0x11d90u, 0x11d91u}, {0x11d93u, 0x11d98u},
  {0x11da0u, 0x11da9u}, {0x11ee0u, 0x11ef6u}, {0x11f00u, 0x11f10u}, {0x11f12u, 0x11f3au},
  {0x11f3eu, 0x11f42u}, {0x11f50u, 0x11f59u}, {0x11fb0u, 0x11fb0u}, {0x12000u, 0x12399u},
  {0x12480u, 0x12543u}, {0x12f90u, 0x12ff0u}, {0x13000u, 0x1342fu}, {0x13440u, 0x13455u},
  {0x14400u, 0x14646u}, {0x16800u, 0x16a38u}, {0x16a40u, 0x16a5eu}, {0x16a60u, 0x16a69u},
  {0x16a70u, 0x16abeu}, {0x16ac0u, 0x16ac9u}, {0x16ad0u, 0x16aedu}, {0x16af0u, 0x16af4u},
  {0x16b00u, 0x16b36u}, {0x16b40u, 0x16b43u}, {0x16b50u, 0x16b59u}, {0x16b63u, 0x16b77u},
  {0x16b7du, 0x16b8fu}, {0x16e40u, 0x16e7fu}, {0x16f00u, 0x16f4au}, {0x16f4fu, 0x16f87u},
  {0x16f8fu, 0x16f9fu}, {0x16fe0u, 0x16fe1u}, {0x16fe3u, 0x16fe4u}, {0x16ff0u, 0x16ff1u},
  {0x17000u, 0x187f7u}, {0x18800u, 0x18cd5u}, {0x18d00u, 0x18d08u}, {0x1aff0u, 0x1aff3u},
  {0x1aff5u, 0x1affbu}, {0x1affdu, 0x1affeu}, {0x1b000u, 0x1b122u}, {0x1b132u, 0x1b132u},
  {0x1b150u, 0x1b152u}, {0x1b155u, 0x1b155u}, {0x1b164u, 0x1b167u}, {0x1b170u, 0x1b2fbu},
  {0x1bc00u, 0x1bc6au}, {0x1bc70u, 0x1bc7cu}, {0x1bc80u, 0x1bc88u}, {0x1bc90u, 0x1bc99u},
  {0x1bc9du, 0x1bc9eu}, {0x1cf00u, 0x1cf2du}, {0x1cf30u, 0x1cf46u}, {0x1d165u, 0x1d169u},
  {0x1d16du, 0x1d172u}, {0x1d17bu, 0x1d182u}, {0x1d185u, 0x1d18bu}, {0x1d1aau, 0x1d1adu},
  {0x1d242u, 0x1d244u}, {0x1d400u, 0x1d454u}, {0x1d456u, 0x1d49cu}, {0x1d49eu, 0x1d49fu},
  {0x1d4a2u, 0x1d4a2u}, {0x1d4a5u, 0x1d4a6u}, {0x1d4a9u, 0x1d4acu}, {0x1d4aeu, 0x1d4b9u},
  {0x1d4bbu, 0x1d4bbu}, {0x1d4bdu, 0x1d4c3u}, {0x1d4c5u, 0x1d505u}, {0x1d507u, 0x1d50au},
  {0x1d50du, 0x1d514u}, {0x1d516u, 0x1d51cu}, {0x1d51eu, 0x1d539u}, {0x1d53bu, 0x1d53eu},
  {0x1d540u, 0x1d544u}, {0x1d546u, 0x1d546u}, {0x1d54au, 0x1d550u}, {0x1d552u, 0x1d6a5u},
  {0x1d6a8u, 0x1d6c0u}, {0x1d6c2u, 0x1d6dau}, {0x1d6dcu, 0x1d6fau}, {0x1d6fcu, 0x1d714u},
  {0x1d716u, 0x1d734u}, {0x1d736u, 0x1d74eu}, {0x1d750u, 0x1d76eu}, {0x1d770u, 0x1d788u},
  {0x1d78au, 0x1d7a8u}, {0x1d7aau, 0x1d7c2u}, {0x1d7c4u, 0x1d7cbu}, {0x1d7ceu, 0x1d7ffu},
  {0x1da00u, 0x1da36u}, {0x1da3bu, 0x1da6cu}, {0x1da75u, 0x1da75u}, {0x1da84u, 0x1da84u},
  {0x1da9bu, 0x1da9fu}, {0x1daa1u, 0x1daafu}, {0x1df00u, 0x1df1eu}, {0x1df25u, 0x1df2au},
  {0x1e000u, 0x1e006u}, {0x1e008u, 0x1e018u}, {0x1e01bu, 0x1e021u}, {0x1e023u, 0x1e024u},
  {0x1e026u, 0x1e02au}, {0x1e030u, 0x1e06du}, {0x1e08fu, 0x1e08fu}, {0x1e100u, 0x1e12cu},
  {0x1e130u, 0x1e13du}, {0x1e140u, 0x1e149u}, {0x1e14eu, 0x1e14eu}, {0x1e290u, 0x1e2aeu},
  {0x1e2c0u, 0x1e2f9u}, {0x1e4d0u, 0x1e4f9u}, {0x1e7e0u, 0x1e7e6u}, {0x1e7e8u, 0x1e7ebu},
  {0x1e7edu, 0x1e7eeu}, {0x1e7f0u, 0x1e7feu}, {0x1e800u, 0x1e8c4u}, {0x1e8d0u, 0x1e8d6u},
  {0x1e900u, 0x1e94bu}, {0x1e950u, 0x1e959u}, {0x1ee00u, 0x1ee03u}, {0x1ee05u, 0x1ee1fu},
  {0x1ee21u, 0x1ee22u}, {0x1ee24u, 0x1ee24u}, {0x1ee27u, 0x1ee27u}, {0x1ee29u, 0x1ee32u},
  {0x1ee34u, 0x1ee37u}, {0x1ee39u, 0x1ee39u}, {0x1ee3bu, 0x1ee3bu}, {0x1ee42u, 0x1ee42u},
  {0x1ee47u, 0x1ee47u}, {0x1ee49u, 0x1ee49u}, {0x1ee4bu, 0x1ee4bu}, {0x1ee4du, 0x1ee4fu},
  {0x1ee51u, 0x1ee52u}, {0x1ee54u, 0x1ee54u}, {0x1ee57u, 0x1ee57u}, {0x1ee59u, 0x1ee59u},
  {0x1ee5bu, 0x1ee5bu}, {0x1ee5du, 0x1ee5du}, {0x1ee5fu, 0x1ee5fu}, {0x1ee61u, 0x1ee62u},
  {0x1ee64u, 0x1ee64u}, {0x1ee67u, 0x1ee6au}, {0x1ee6cu, 0x1ee72u}, {0x1ee74u, 0x1ee77u},
  {0x1ee79u, 0x1ee7cu}, {0x1ee7eu, 0x1ee7eu}, {0x1ee80u, 0x1ee89u}, {0x1ee8bu, 0x1ee9bu},
  {0x1eea1u, 0x1eea3u}, {0x1eea5u, 0x1eea9u}, {0x1eeabu, 0x1eebbu}, {0x1fbf0u, 0x1fbf9u},
  {0x20000u, 0x2a6dfu}, {0x2a700u, 0x2b739u}, {0x2b740u, 0x2b81du}, {0x2b820u, 0x2cea1u},
  {0x2ceb0u, 0x2ebe0u}, {0x2f800u, 0x2fa1du}, {0x30000u, 0x3134au}, {0x31350u, 0x323afu},
  {0xe0100u, 0xe01efu},
};

static bool is_word_cp(uint32_t cp) {
  if (cp < 0x80u) {
    return (cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z') || (cp >= '0' && cp <= '9') || cp == '_';
  }
  size_t lo = 0;
  size_t hi = sizeof(word_ranges) / sizeof(word_ranges[0]);
  while (lo < hi) {
    size_t mid = lo + (hi - lo) / 2;
    if (cp < word_ranges[mid][0]) {
      hi = mid;
    } else if (cp > word_ranges[mid][1]) {
      lo = mid + 1;
    } else {
      return true;
    }
  }
  return false;
}

static size_t utf8_decode(const char *s, size_t len, uint32_t *cp) {
  if (len == 0) {
    *cp = 0;
    return 0;
  }
  unsigned char b0 = (unsigned char)s[0];
  if (b0 < 0x80u) {
    *cp = b0;
    return 1;
  }
  if ((b0 & 0xE0u) == 0xC0u && len >= 2) {
    unsigned char b1 = (unsigned char)s[1];
    if ((b1 & 0xC0u) == 0x80u) {
      uint32_t v = ((uint32_t)(b0 & 0x1Fu) << 6) | (uint32_t)(b1 & 0x3Fu);
      if (v >= 0x80u) {
        *cp = v;
        return 2;
      }
    }
  } else if ((b0 & 0xF0u) == 0xE0u && len >= 3) {
    unsigned char b1 = (unsigned char)s[1];
    unsigned char b2 = (unsigned char)s[2];
    if ((b1 & 0xC0u) == 0x80u && (b2 & 0xC0u) == 0x80u) {
      uint32_t v = ((uint32_t)(b0 & 0x0Fu) << 12) | ((uint32_t)(b1 & 0x3Fu) << 6) | (uint32_t)(b2 & 0x3Fu);
      if (v >= 0x800u && (v < 0xD800u || v > 0xDFFFu)) {
        *cp = v;
        return 3;
      }
    }
  } else if ((b0 & 0xF8u) == 0xF0u && len >= 4) {
    unsigned char b1 = (unsigned char)s[1];
    unsigned char b2 = (unsigned char)s[2];
    unsigned char b3 = (unsigned char)s[3];
    if ((b1 & 0xC0u) == 0x80u && (b2 & 0xC0u) == 0x80u && (b3 & 0xC0u) == 0x80u) {
      uint32_t v = ((uint32_t)(b0 & 0x07u) << 18) | ((uint32_t)(b1 & 0x3Fu) << 12) |
                   ((uint32_t)(b2 & 0x3Fu) << 6) | (uint32_t)(b3 & 0x3Fu);
      if (v >= 0x10000u && v <= 0x10FFFFu) {
        *cp = v;
        return 4;
      }
    }
  }
  *cp = 0xFFFDu;
  return 1;
}

static bool prev_is_word(const char *base, size_t pos) {
  if (pos == 0) return false;
  size_t k = pos - 1;
  while (k > 0 && pos - k < 4 && (((unsigned char)base[k] & 0xC0u) == 0x80u)) k--;
  uint32_t cp = 0;
  size_t step = utf8_decode(base + k, pos - k, &cp);
  if (k + step != pos) return false;
  return is_word_cp(cp);
}

static bool next_is_word(const char *base, size_t len, size_t pos) {
  if (pos >= len) return false;
  uint32_t cp = 0;
  utf8_decode(base + pos, len - pos, &cp);
  return is_word_cp(cp);
}

static size_t is_js_space_at(const char *s, size_t len) {
  if (len == 0) return 0;
  unsigned char c = (unsigned char)s[0];
  if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f') return 1;
  if (c < 0x80u) return 0;
  static const char *const wide[] = {
    "\xC2\xA0", "\xE1\x9A\x80", "\xE2\x80\x80", "\xE2\x80\x81", "\xE2\x80\x82", "\xE2\x80\x83",
    "\xE2\x80\x84", "\xE2\x80\x85", "\xE2\x80\x86", "\xE2\x80\x87", "\xE2\x80\x88", "\xE2\x80\x89",
    "\xE2\x80\x8A", "\xE2\x80\xA8", "\xE2\x80\xA9", "\xE2\x80\xAF", "\xE2\x81\x9F", "\xE3\x80\x80",
    "\xEF\xBB\xBF",
  };
  for (size_t i = 0; i < sizeof(wide) / sizeof(wide[0]); i++) {
    size_t wl = strlen(wide[i]);
    if (len >= wl && memcmp(s, wide[i], wl) == 0) return wl;
  }
  return 0;
}

static const uint32_t sha256_k[64] = {
  0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
  0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
  0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
  0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
  0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
  0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
  0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
  0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
  0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
  0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
  0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
  0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
  0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
  0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
  0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
  0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

static inline uint32_t rotr32(uint32_t x, int n) {
  return (x >> n) | (x << (32 - n));
}

static void sha256_transform(uint32_t state[8], const uint8_t block[64]) {
  uint32_t w[64];
  for (int i = 0; i < 16; i++) {
    w[i] = ((uint32_t)block[i * 4] << 24) |
           ((uint32_t)block[i * 4 + 1] << 16) |
           ((uint32_t)block[i * 4 + 2] << 8) |
           (uint32_t)block[i * 4 + 3];
  }
  for (int i = 16; i < 64; i++) {
    uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
    uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
    w[i] = w[i - 16] + s0 + w[i - 7] + s1;
  }
  uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
  uint32_t e = state[4], f = state[5], g = state[6], h = state[7];
  for (int i = 0; i < 64; i++) {
    uint32_t s1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
    uint32_t ch = (e & f) ^ ((~e) & g);
    uint32_t temp1 = h + s1 + ch + sha256_k[i] + w[i];
    uint32_t s0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
    uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
    uint32_t temp2 = s0 + maj;
    h = g;
    g = f;
    f = e;
    e = d + temp1;
    d = c;
    c = b;
    b = a;
    a = temp1 + temp2;
  }
  state[0] += a;
  state[1] += b;
  state[2] += c;
  state[3] += d;
  state[4] += e;
  state[5] += f;
  state[6] += g;
  state[7] += h;
}

static void sha256_hex(const void *data, size_t len, char out[65]) {
  uint32_t state[8] = {
    0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
    0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
  };
  const uint8_t *msg = (const uint8_t *)data;
  uint8_t buf[64];
  size_t pos = 0;
  while (len - pos >= 64) {
    sha256_transform(state, msg + pos);
    pos += 64;
  }
  size_t rem = len - pos;
  memset(buf, 0, sizeof(buf));
  if (rem) memcpy(buf, msg + pos, rem);
  buf[rem] = 0x80u;
  if (rem >= 56) {
    sha256_transform(state, buf);
    memset(buf, 0, sizeof(buf));
  }
  uint64_t bit_len = (uint64_t)len * 8u;
  for (int i = 0; i < 8; i++) {
    buf[56 + i] = (uint8_t)(bit_len >> ((7 - i) * 8));
  }
  sha256_transform(state, buf);
  for (int i = 0; i < 64; i++) out[i] = "0123456789abcdef"[state[i / 8] >> (28 - i % 8 * 4) & 15];
  out[64] = '\0';
}

static bool is_file(const char *path) {
  struct stat st;
  return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static bool is_dir(const char *path) {
  struct stat st;
  return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static unsigned char entry_type(DIR *dir, const struct dirent *ent) {
  if (ent->d_type != DT_UNKNOWN) return ent->d_type;
  struct stat st;
  if (fstatat(dirfd(dir), ent->d_name, &st, AT_SYMLINK_NOFOLLOW) != 0) return DT_UNKNOWN;
  return S_ISDIR(st.st_mode) ? DT_DIR : S_ISREG(st.st_mode) ? DT_REG : DT_UNKNOWN;
}

static bool read_regular(const char *path, Buf *b) {
  int fd = open(path, O_RDONLY | O_NONBLOCK);
  if (fd < 0) return false;
  struct stat st;
  bool ok = fstat(fd, &st) == 0 && S_ISREG(st.st_mode);
  b->len = 0;
  buf_reserve(b, ok ? (size_t)st.st_size + 1 : 0);
  while (ok) {
    ssize_t n = read(fd, b->data + b->len, b->cap - b->len - 1);
    if (n < 0) ok = false;
    if (n <= 0) break;
    b->len += (size_t)n;
    buf_reserve(b, 1);
  }
  close(fd);
  if (!ok) b->len = 0;
  b->data[b->len] = '\0';
  return ok;
}

static char *on_disk(const char *path, size_t *out_len) {
  Buf b;
  buf_init(&b);
  read_regular(path, &b);
  *out_len = b.len;
  return buf_take(&b);
}

static bool ends_with(const char *s, const char *suffix) {
  size_t sl = strlen(s);
  size_t su = strlen(suffix);
  return sl >= su && memcmp(s + sl - su, suffix, su) == 0;
}

static bool has_path_segment(const char *path, const char *seg) {
  size_t slen = strlen(seg);
  const char *p = path;
  while ((p = strstr(p, seg)) != NULL) {
    bool left_ok = (p == path || p[-1] == '/');
    bool right_ok = (p[slen] == '/' || p[slen] == '\0');
    if (left_ok && right_ok) return true;
    p += 1;
  }
  return false;
}

static bool is_agent_config_markdown(const char *path) {
  if (!path) return false;
  const char *sl = strrchr(path, '/');
  const char *base = sl ? sl + 1 : path;
  if (strcmp(base, "SKILL.md") == 0) return true;
  return has_path_segment(path, "modules/home/skills") ||
         has_path_segment(path, "modules/home/agent-instructions") ||
         has_path_segment(path, "modules/home/claude") ||
         has_path_segment(path, "modules/home/antigravity");
}

static bool is_markdown(const char *path) {
  if (!path) return false;
  if (!(ends_with(path, ".md") || ends_with(path, ".mdx") || ends_with(path, ".markdown"))) {
    return false;
  }
  return !is_agent_config_markdown(path);
}


static char *path_dirname(const char *path) {
  if (!path || !path[0]) return xstrdup(".");
  size_t len = strlen(path);
  while (len > 1 && path[len - 1] == '/') len--;
  while (len > 0 && path[len - 1] != '/') len--;
  if (len == 0) return xstrdup(".");
  while (len > 1 && path[len - 1] == '/') len--;
  return xstrdup_n(path, len);
}

static const char *path_basename(const char *path) {
  const char *sl = strrchr(path, '/');
  return sl ? sl + 1 : path;
}

static char *path_resolve(const char *base, const char *rel) {
  Buf combined;
  buf_init(&combined);
  if (rel && rel[0] == '/') {
    buf_put(&combined, rel);
  } else if (rel && rel[0]) {
    buf_printf(&combined, "%s/%s", base, rel);
  } else {
    buf_put(&combined, base);
  }
  char **parts = NULL;
  size_t nparts = 0;
  size_t cap = 0;
  const char *p = combined.data;
  while (*p) {
    while (*p == '/') p++;
    if (!*p) break;
    const char *s = p;
    while (*p && *p != '/') p++;
    size_t plen = (size_t)(p - s);
    if (plen == 1 && s[0] == '.') continue;
    if (plen == 2 && s[0] == '.' && s[1] == '.') {
      if (nparts > 0) {
        free(parts[--nparts]);
      }
      continue;
    }
    if (nparts == cap) {
      cap = cap ? cap * 2 : 16;
      parts = xrealloc(parts, cap * sizeof(char *));
    }
    parts[nparts++] = xstrdup_n(s, plen);
  }
  buf_free(&combined);
  Buf out;
  buf_init(&out);
  if (nparts == 0) {
    buf_putc(&out, '/');
  } else {
    for (size_t i = 0; i < nparts; i++) {
      buf_putc(&out, '/');
      buf_put(&out, parts[i]);
      free(parts[i]);
    }
  }
  free(parts);
  return buf_take(&out);
}

static char *g_pwd = NULL;
static char *g_grants = NULL;
static char *g_baselines = NULL;

static void init_globals(void) {
  const char *xdg = getenv("XDG_STATE_HOME");
  const char *home = getenv("HOME");
  Buf b;
  buf_init(&b);
  if (xdg && xdg[0]) {
    buf_printf(&b, "%s/doc-lock", xdg);
  } else {
    buf_printf(&b, "%s/.local/state/doc-lock", home ? home : "");
  }
  g_grants = buf_take(&b);
  buf_init(&b);
  buf_printf(&b, "%s/baseline", g_grants);
  g_baselines = buf_take(&b);

  char cwdbuf[PATH_MAX];
  const char *pwd_env = getenv("PWD");
  struct stat st_env, st_dot;
  if (pwd_env && pwd_env[0] == '/' &&
      stat(pwd_env, &st_env) == 0 && S_ISDIR(st_env.st_mode) &&
      stat(".", &st_dot) == 0 &&
      st_env.st_dev == st_dot.st_dev && st_env.st_ino == st_dot.st_ino) {
    g_pwd = xstrdup(pwd_env);
    size_t l = strlen(g_pwd);
    while (l > 1 && g_pwd[l - 1] == '/') g_pwd[--l] = '\0';
  } else if (getcwd(cwdbuf, sizeof(cwdbuf))) {
    g_pwd = xstrdup(cwdbuf);
  } else {
    g_pwd = xstrdup(".");
  }
}

static void init_path(void) {
#ifdef GIT_BIN_DIR
  const char *cur = getenv("PATH");
  Buf path;
  buf_init(&path);
  buf_put(&path, GIT_BIN_DIR);
  if (cur) {
    buf_putc(&path, ':');
    buf_put(&path, cur);
  }
  setenv("PATH", path.data, 1);
  buf_free(&path);
#endif
}

static char *absolute_path(const char *path) {
  if (path[0] == '/') return xstrdup(path);
  Buf b;
  buf_init(&b);
  if (strcmp(g_pwd, "/") == 0) {
    buf_printf(&b, "/%s", path);
  } else {
    buf_printf(&b, "%s/%s", g_pwd, path);
  }
  return buf_take(&b);
}

static void enter_dir(const char *dir) {
  char *target = path_resolve(g_pwd, dir);
  if (chdir(target) != 0) {
    fd_printf(STDERR_FILENO, "doc-lock: chdir %s: %s\n", target, strerror(errno));
    free(target);
    exit(1);
  }
  free(g_pwd);
  g_pwd = target;
}

static bool j_present(const JVal *v) {
  return v != NULL && v->type != J_NULL && !(v->type == J_BOOL && !v->u.b);
}

static const JVal *j_alt2(const JVal *a, const JVal *b) {
  if (j_present(a)) return a;
  if (j_present(b)) return b;
  return NULL;
}

static char *j_as_text(const JVal *v) {
  if (!v) return xstrdup("");
  if (v->type == J_STR || v->type == J_NUM) return xstrdup(v->u.s);
  if (v->type == J_BOOL) return xstrdup(v->u.b ? "true" : "false");
  return xstrdup("");
}

typedef enum {
  LANG_NONE = 0,
  LANG_TS,
  LANG_TSX,
  LANG_JS,
  LANG_PY,
  LANG_RS,
  LANG_GO,
  LANG_NIX,
  LANG_BASH,
  LANG_SWIFT,
  LANG_KT,
  LANG_JAVA,
  LANG_C,
  LANG_CPP,
  LANG_CS,
  LANG_RB,
  LANG_LUA,
  LANG_EX,
  LANG_HS,
  LANG_PHP,
  LANG_SCALA,
  LANG_YAML,
  LANG_CSS,
  LANG_HTML,
  LANG_HCL,
  LANG_ZIG
} Lang;

static Lang language_for_path(const char *path) {
  const char *base = path_basename(path);
  const char *dot = strrchr(base, '.');
  const char *ext = (dot && dot[1]) ? dot + 1 : path;
  if (strcmp(ext, "ts") == 0 || strcmp(ext, "mts") == 0 || strcmp(ext, "cts") == 0) return LANG_TS;
  if (strcmp(ext, "tsx") == 0) return LANG_TSX;
  if (strcmp(ext, "js") == 0 || strcmp(ext, "jsx") == 0 || strcmp(ext, "mjs") == 0 || strcmp(ext, "cjs") == 0) return LANG_JS;
  if (strcmp(ext, "py") == 0 || strcmp(ext, "pyi") == 0) return LANG_PY;
  if (strcmp(ext, "rs") == 0) return LANG_RS;
  if (strcmp(ext, "go") == 0) return LANG_GO;
  if (strcmp(ext, "nix") == 0) return LANG_NIX;
  if (strcmp(ext, "sh") == 0 || strcmp(ext, "bash") == 0 || strcmp(ext, "zsh") == 0) return LANG_BASH;
  if (strcmp(ext, "swift") == 0) return LANG_SWIFT;
  if (strcmp(ext, "kt") == 0 || strcmp(ext, "kts") == 0) return LANG_KT;
  if (strcmp(ext, "java") == 0) return LANG_JAVA;
  if (strcmp(ext, "c") == 0 || strcmp(ext, "h") == 0) return LANG_C;
  if (strcmp(ext, "cc") == 0 || strcmp(ext, "cpp") == 0 || strcmp(ext, "cxx") == 0 || strcmp(ext, "hh") == 0 || strcmp(ext, "hpp") == 0) return LANG_CPP;
  if (strcmp(ext, "cs") == 0) return LANG_CS;
  if (strcmp(ext, "rb") == 0) return LANG_RB;
  if (strcmp(ext, "lua") == 0) return LANG_LUA;
  if (strcmp(ext, "ex") == 0 || strcmp(ext, "exs") == 0) return LANG_EX;
  if (strcmp(ext, "hs") == 0) return LANG_HS;
  if (strcmp(ext, "php") == 0) return LANG_PHP;
  if (strcmp(ext, "scala") == 0) return LANG_SCALA;
  if (strcmp(ext, "yml") == 0 || strcmp(ext, "yaml") == 0) return LANG_YAML;
  if (strcmp(ext, "css") == 0) return LANG_CSS;
  if (strcmp(ext, "html") == 0 || strcmp(ext, "htm") == 0) return LANG_HTML;
  if (strcmp(ext, "tf") == 0 || strcmp(ext, "hcl") == 0) return LANG_HCL;
  if (strcmp(ext, "zig") == 0) return LANG_ZIG;
  return LANG_NONE;
}

static Lang comment_pool_id(Lang lang) {
  if (lang == LANG_TS || lang == LANG_TSX || lang == LANG_JS) return LANG_TS;
  if (lang == LANG_C || lang == LANG_CPP) return LANG_C;
  return lang;
}

static bool same_comment_pool(Lang a, Lang b) {
  return a != LANG_NONE && b != LANG_NONE && comment_pool_id(a) == comment_pool_id(b);
}

typedef struct {
  size_t start;
  size_t end;
  uint32_t start_line;
  uint32_t start_col;
  uint32_t end_line;
  uint32_t end_col;
  char *text;
} Comment;

typedef struct {
  Comment *items;
  size_t len;
  size_t cap;
} CommentList;

static void clist_init(CommentList *cl) {
  cl->items = NULL;
  cl->len = 0;
  cl->cap = 0;
}

static void clist_free(CommentList *cl) {
  for (size_t i = 0; i < cl->len; i++) free(cl->items[i].text);
  free(cl->items);
  cl->items = NULL;
  cl->len = 0;
  cl->cap = 0;
}

static void clist_push(CommentList *cl, const char *src, size_t start, size_t end) {
  if (end <= start) return;
  if (cl->len == cl->cap) {
    cl->cap = cl->cap ? cl->cap * 2 : 16;
    cl->items = xrealloc(cl->items, cl->cap * sizeof(Comment));
  }
  Comment *c = &cl->items[cl->len++];
  c->start = start;
  c->end = end;
  c->start_line = 0;
  c->start_col = 0;
  c->end_line = 0;
  c->end_col = 0;
  c->text = xstrdup_n(src + start, end - start);
}

static size_t eol_pos(const char *s, size_t len, size_t i) {
  while (i < len && s[i] != '\n') i++;
  if (i > 0 && i < len && s[i] == '\n' && s[i - 1] == '\r') return i - 1;
  return i;
}

static bool find_heredoc_end(const char *s, size_t len, size_t from, const char *delim, size_t dlen, bool strip_tabs, size_t *after_out) {
  size_t i = from;
  while (i < len) {
    size_t ls = i;
    if (strip_tabs) {
      while (i < len && s[i] == '\t') i++;
    }
    size_t le = i;
    while (le < len && s[le] != '\n' && s[le] != '\r') le++;
    if (le - i == dlen && memcmp(s + i, delim, dlen) == 0) {
      if (le < len && s[le] == '\r') le++;
      if (le < len && s[le] == '\n') le++;
      *after_out = le;
      return true;
    }
    (void)ls;
    i = le;
    if (i < len && s[i] == '\r') i++;
    if (i < len && s[i] == '\n') i++;
  }
  return false;
}

enum { CH_PLAIN, CH_SPACE, CH_WORD, CH_MARK };

static const unsigned char char_class[256] = {
  [' '] = CH_SPACE, ['\t'] = CH_SPACE, ['\n'] = CH_SPACE, ['\r'] = CH_SPACE, ['\v'] = CH_SPACE, ['\f'] = CH_SPACE,
  ['/'] = CH_MARK, ['#'] = CH_MARK, ['\\'] = CH_MARK, ['@'] = CH_MARK, ['$'] = CH_MARK, ['"'] = CH_MARK,
  ['\''] = CH_MARK, ['`'] = CH_MARK, ['{'] = CH_MARK, ['}'] = CH_MARK, ['<'] = CH_MARK,
  ['0'] = CH_WORD, ['1'] = CH_WORD, ['2'] = CH_WORD, ['3'] = CH_WORD, ['4'] = CH_WORD, ['5'] = CH_WORD,
  ['6'] = CH_WORD, ['7'] = CH_WORD, ['8'] = CH_WORD, ['9'] = CH_WORD, ['_'] = CH_WORD,
  ['a'] = CH_WORD, ['b'] = CH_WORD, ['c'] = CH_WORD, ['d'] = CH_WORD, ['e'] = CH_WORD, ['f'] = CH_WORD,
  ['g'] = CH_WORD, ['h'] = CH_WORD, ['i'] = CH_WORD, ['j'] = CH_WORD, ['k'] = CH_WORD, ['l'] = CH_WORD,
  ['m'] = CH_WORD, ['n'] = CH_WORD, ['o'] = CH_WORD, ['p'] = CH_WORD, ['q'] = CH_WORD, ['r'] = CH_WORD,
  ['s'] = CH_WORD, ['t'] = CH_WORD, ['u'] = CH_WORD, ['v'] = CH_WORD, ['w'] = CH_WORD, ['x'] = CH_WORD,
  ['y'] = CH_WORD, ['z'] = CH_WORD,
  ['A'] = CH_WORD, ['B'] = CH_WORD, ['C'] = CH_WORD, ['D'] = CH_WORD, ['E'] = CH_WORD, ['F'] = CH_WORD,
  ['G'] = CH_WORD, ['H'] = CH_WORD, ['I'] = CH_WORD, ['J'] = CH_WORD, ['K'] = CH_WORD, ['L'] = CH_WORD,
  ['M'] = CH_WORD, ['N'] = CH_WORD, ['O'] = CH_WORD, ['P'] = CH_WORD, ['Q'] = CH_WORD, ['R'] = CH_WORD,
  ['S'] = CH_WORD, ['T'] = CH_WORD, ['U'] = CH_WORD, ['V'] = CH_WORD, ['W'] = CH_WORD, ['X'] = CH_WORD,
  ['Y'] = CH_WORD, ['Z'] = CH_WORD,
};

static bool is_ident_char(unsigned char c) {
  return char_class[c] == CH_WORD;
}

static size_t skip_class(const char *s, size_t len, size_t i, unsigned char class) {
  while (i < len && char_class[(unsigned char)s[i]] == class) i++;
  return i;
}

static bool js_kw_expects_regex(const char *w, size_t wlen) {
  static const char *const kws[] = {
    "return", "throw", "case", "delete", "void", "typeof", "instanceof",
    "in", "of", "new", "else", "do", "yield", "await", "export", "default"
  };
  for (size_t i = 0; i < sizeof(kws) / sizeof(kws[0]); i++) {
    if (strlen(kws[i]) == wlen && memcmp(w, kws[i], wlen) == 0) return true;
  }
  return false;
}

static size_t skip_quoted_escape(const char *s, size_t len, size_t i, char quote, bool multiline) {
  i++;
  while (i < len) {
    char c = s[i];
    if (c == '\\') {
      i += (i + 1 < len) ? 2 : 1;
      continue;
    }
    if (!multiline && c == '\n') {
      return i;
    }
    if (c == quote) {
      return i + 1;
    }
    i++;
  }
  return len;
}

static void scan_c_like(Lang lang, const char *s, size_t len, CommentList *cl) {
  bool no_block = (lang == LANG_ZIG);
  bool nested_block = (lang == LANG_RS || lang == LANG_SWIFT || lang == LANG_KT || lang == LANG_SCALA);
  bool has_hash = (lang == LANG_HCL || lang == LANG_PHP);
  bool has_php_attr = (lang == LANG_PHP);
  bool has_js_regex = (lang == LANG_JS || lang == LANG_TS || lang == LANG_TSX);
  bool has_js_tmpl = (lang == LANG_JS || lang == LANG_TS || lang == LANG_TSX);
  bool has_backtick_raw = (lang == LANG_GO);
  bool has_rust = (lang == LANG_RS);
  bool has_swift = (lang == LANG_SWIFT);
  bool has_cpp = (lang == LANG_CPP);
  bool has_cs = (lang == LANG_CS);
  bool has_triple_dq = (lang == LANG_JAVA || lang == LANG_KT || lang == LANG_SCALA || lang == LANG_SWIFT || lang == LANG_CS);
  bool triple_dq_esc = (lang == LANG_JAVA || lang == LANG_SWIFT);
  bool single_line_str = (lang == LANG_JS || lang == LANG_TS || lang == LANG_TSX || lang == LANG_C || lang == LANG_CPP || lang == LANG_JAVA);
  bool no_single_quote = (lang == LANG_SWIFT);
  bool char_or_sym_only = (lang == LANG_RS || lang == LANG_SCALA);

  int tmpl_stack[64];
  int tmpl_top = 0;
  bool can_regex = true;
  size_t i = 0;

  while (i < len) {
    char c = s[i];
    char c2 = (i + 1 < len) ? s[i + 1] : '\0';

    unsigned char class = char_class[(unsigned char)c];
    if (class == CH_SPACE) {
      i = skip_class(s, len, i + 1, CH_SPACE);
      continue;
    }
    if (class == CH_PLAIN) goto plain;
    if (class == CH_WORD && !(has_rust && (c == 'r' || c2 == 'r')) && !(has_cpp && c == 'R')) goto word;

    if (c == '/' && c2 == '/') {
      size_t end = eol_pos(s, len, i + 2);
      clist_push(cl, s, i, end);
      i = end;
      continue;
    }

    if (!no_block && c == '/' && c2 == '*') {
      size_t start = i;
      i += 2;
      int depth = 1;
      while (i < len && depth > 0) {
        if (nested_block && s[i] == '/' && i + 1 < len && s[i + 1] == '*') {
          depth++;
          i += 2;
        } else if (s[i] == '*' && i + 1 < len && s[i + 1] == '/') {
          depth--;
          i += 2;
        } else {
          i++;
        }
      }
      clist_push(cl, s, start, i);
      continue;
    }

    if (has_hash && c == '#') {
      if (has_php_attr && c2 == '[') {
        i++;
        continue;
      }
      size_t end = eol_pos(s, len, i + 1);
      clist_push(cl, s, i, end);
      i = end;
      continue;
    }

    if (lang == LANG_ZIG && c == '\\' && c2 == '\\') {
      i = eol_pos(s, len, i + 2);
      can_regex = false;
      continue;
    }

    if (has_js_regex && c == '/' && can_regex && c2 != '/' && c2 != '*' && c2 != '>') {
      i++;
      bool in_class = false;
      while (i < len) {
        char rc = s[i];
        if (rc == '\\') {
          i += (i + 1 < len) ? 2 : 1;
          continue;
        }
        if (rc == '\n') break;
        if (rc == '[') {
          in_class = true;
        } else if (rc == ']' && in_class) {
          in_class = false;
        } else if (rc == '/' && !in_class) {
          i++;
          while (i < len && ((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= 'A' && s[i] <= 'Z'))) i++;
          break;
        }
        i++;
      }
      can_regex = false;
      continue;
    }

    if (has_rust && (c == 'r' || ((c == 'b' || c == 'c') && c2 == 'r'))) {
      bool word_start = (i == 0 || !is_ident_char((unsigned char)s[i - 1]));
      if (word_start) {
        size_t j = i + (c == 'r' ? 1 : 2);
        size_t hashes = 0;
        while (j < len && s[j] == '#') {
          hashes++;
          j++;
        }
        if (j < len && s[j] == '"') {
          i = j + 1;
          while (i < len) {
            if (s[i] == '"') {
              size_t k = 0;
              while (k < hashes && i + 1 + k < len && s[i + 1 + k] == '#') k++;
              if (k == hashes) {
                i = i + 1 + hashes;
                break;
              }
            }
            i++;
          }
          can_regex = false;
          continue;
        }
      }
    }

    if (has_cpp && c == 'R' && c2 == '"' && (i == 0 || !is_ident_char((unsigned char)s[i - 1]))) {
      size_t j = i + 2;
      while (j < len && j - (i + 2) <= 16 && s[j] != '(' && s[j] != ' ' && s[j] != '\t' && s[j] != '\n' && s[j] != ')' && s[j] != '\\') {
        j++;
      }
      if (j < len && s[j] == '(') {
        const char *delim = s + i + 2;
        size_t dlen = j - (i + 2);
        i = j + 1;
        while (i < len) {
          if (s[i] == ')' && i + 1 + dlen < len && memcmp(s + i + 1, delim, dlen) == 0 && s[i + 1 + dlen] == '"') {
            i = i + 2 + dlen;
            break;
          }
          i++;
        }
        can_regex = false;
        continue;
      }
    }

    if (has_swift && c == '#') {
      size_t j = i;
      size_t hashes = 0;
      while (j < len && s[j] == '#') {
        hashes++;
        j++;
      }
      if (j < len && s[j] == '"') {
        bool is_triple = (j + 2 < len && s[j + 1] == '"' && s[j + 2] == '"');
        i = j + (is_triple ? 3 : 1);
        while (i < len) {
          if (s[i] == '\\') {
            size_t k = 0;
            while (k < hashes && i + 1 + k < len && s[i + 1 + k] == '#') k++;
            if (k == hashes && i + 1 + k < len) {
              i += 2 + hashes;
              continue;
            }
          }
          if (is_triple) {
            if (i + 2 < len && s[i] == '"' && s[i + 1] == '"' && s[i + 2] == '"') {
              size_t k = 0;
              while (k < hashes && i + 3 + k < len && s[i + 3 + k] == '#') k++;
              if (k == hashes) {
                i += 3 + hashes;
                break;
              }
            }
          } else {
            if (s[i] == '"') {
              size_t k = 0;
              while (k < hashes && i + 1 + k < len && s[i + 1 + k] == '#') k++;
              if (k == hashes) {
                i += 1 + hashes;
                break;
              }
            }
            if (s[i] == '\n') break;
          }
          i++;
        }
        can_regex = false;
        continue;
      }
    }

    if (has_cs && ((c == '@' && c2 == '"') ||
                   ((c == '@' && c2 == '$' && i + 2 < len && s[i + 2] == '"')) ||
                   ((c == '$' && c2 == '@' && i + 2 < len && s[i + 2] == '"')))) {
      i += (c2 == '"' ? 2 : 3);
      while (i < len) {
        if (s[i] == '"') {
          if (i + 1 < len && s[i + 1] == '"') {
            i += 2;
            continue;
          }
          i++;
          break;
        }
        i++;
      }
      can_regex = false;
      continue;
    }

    if (has_triple_dq && c == '"' && c2 == '"' && i + 2 < len && s[i + 2] == '"') {
      size_t q = 3;
      if (has_cs) {
        while (i + q < len && s[i + q] == '"') q++;
      }
      i += q;
      while (i < len) {
        if (triple_dq_esc && s[i] == '\\') {
          i += (i + 1 < len) ? 2 : 1;
          continue;
        }
        if (s[i] == '"') {
          size_t m = 0;
          while (m < q && i + m < len && s[i + m] == '"') m++;
          if (m == q) {
            i += q;
            break;
          }
        }
        i++;
      }
      can_regex = false;
      continue;
    }

    if (c == '"') {
      i = skip_quoted_escape(s, len, i, '"', !single_line_str);
      can_regex = false;
      continue;
    }

    if (c == '\'' && !no_single_quote) {
      if (has_cpp && i > 0 && isxdigit((unsigned char)s[i - 1]) && i + 1 < len && isxdigit((unsigned char)s[i + 1])) {
        i++;
        continue;
      }
      if (char_or_sym_only) {
        if (c2 == '\\') {
          i += 2;
          while (i < len && s[i] != '\'' && s[i] != '\n') {
            if (s[i] == '\\' && i + 1 < len) i += 2;
            else i++;
          }
          if (i < len && s[i] == '\'') i++;
        } else if (i + 1 < len && s[i + 1] != '\n' && s[i + 1] != '\'') {
          uint32_t cp = 0;
          size_t step = utf8_decode(s + i + 1, len - (i + 1), &cp);
          if (i + 1 + step < len && s[i + 1 + step] == '\'') {
            i = i + 2 + step;
          } else {
            i++;
          }
        } else {
          i++;
        }
        can_regex = false;
        continue;
      }
      if (lang == LANG_PHP) {
        i++;
        while (i < len) {
          if (s[i] == '\\' && i + 1 < len && (s[i + 1] == '\\' || s[i + 1] == '\'')) {
            i += 2;
            continue;
          }
          if (s[i] == '\'') {
            i++;
            break;
          }
          i++;
        }
      } else {
        i = skip_quoted_escape(s, len, i, '\'', !single_line_str && lang != LANG_GO && lang != LANG_ZIG && lang != LANG_CS && lang != LANG_KT);
      }
      can_regex = false;
      continue;
    }

    if (has_backtick_raw && c == '`') {
      i++;
      while (i < len && s[i] != '`') i++;
      if (i < len) i++;
      can_regex = false;
      continue;
    }

    if (has_js_tmpl && c == '`') {
      i++;
      for (;;) {
        while (i < len) {
          if (s[i] == '\\') {
            i += (i + 1 < len) ? 2 : 1;
          } else if (s[i] == '$' && i + 1 < len && s[i + 1] == '{') {
            i += 2;
            if (tmpl_top < 64) tmpl_stack[tmpl_top++] = 0;
            can_regex = true;
            goto tmpl_expr_entered;
          } else if (s[i] == '`') {
            i++;
            can_regex = false;
            goto tmpl_done;
          } else {
            i++;
          }
        }
        break;
      }
    tmpl_done:
      continue;
    tmpl_expr_entered:
      continue;
    }

    if (has_js_tmpl && c == '{' && tmpl_top > 0) {
      tmpl_stack[tmpl_top - 1]++;
      i++;
      can_regex = true;
      continue;
    }

    if (has_js_tmpl && c == '}' && tmpl_top > 0) {
      if (tmpl_stack[tmpl_top - 1] > 0) {
        tmpl_stack[tmpl_top - 1]--;
        i++;
        can_regex = true;
        continue;
      }
      tmpl_top--;
      i++;
      while (i < len) {
        if (s[i] == '\\') {
          i += (i + 1 < len) ? 2 : 1;
        } else if (s[i] == '$' && i + 1 < len && s[i + 1] == '{') {
          i += 2;
          if (tmpl_top < 64) tmpl_stack[tmpl_top++] = 0;
          can_regex = true;
          break;
        } else if (s[i] == '`') {
          i++;
          can_regex = false;
          break;
        } else {
          i++;
        }
      }
      continue;
    }

    if ((lang == LANG_HCL || lang == LANG_PHP) && c == '<' && c2 == '<') {
      size_t j = i + 2;
      if (lang == LANG_PHP) {
        if (j >= len || s[j] != '<') goto not_heredoc;
        j++;
      } else {
        if (j < len && s[j] == '-') j++;
      }
      while (j < len && (s[j] == ' ' || s[j] == '\t')) j++;
      char qch = 0;
      if (lang == LANG_PHP && j < len && (s[j] == '\'' || s[j] == '"')) {
        qch = s[j++];
      }
      size_t ds = j;
      while (j < len && is_ident_char((unsigned char)s[j])) j++;
      size_t dlen = j - ds;
      if (dlen > 0) {
        if (qch) {
          if (j < len && s[j] == qch) j++;
          else goto not_heredoc;
        }
        size_t k = j;
        while (k < len && (s[k] == ' ' || s[k] == '\t' || s[k] == '\r')) k++;
        if (k < len && s[k] == '\n') {
          size_t after = 0;
          if (find_heredoc_end(s, len, k + 1, s + ds, dlen, lang == LANG_HCL, &after)) {
            i = after;
            can_regex = false;
            continue;
          }
        }
      }
    }
  not_heredoc:

  word:
    if (class == CH_WORD) {
      size_t start = i;
      i = skip_class(s, len, i + 1, CH_WORD);
      if (has_js_regex) {
        size_t end = i;
        i = skip_class(s, len, i, CH_SPACE);
        can_regex = i < len && s[i] == '/' && js_kw_expects_regex(s + start, end - start);
      }
      continue;
    }

  plain:
    if (has_js_regex) {
      if ((c == '+' && c2 == '+') || (c == '-' && c2 == '-')) {
        i += 2;
        can_regex = false;
        continue;
      }
      if (c == ')' || c == ']') {
        can_regex = false;
      } else if (c == '/' && c2 == '>') {
        i += 2;
        can_regex = false;
        continue;
      } else {
        can_regex = true;
      }
    }
    i++;
  }
}

static void scan_nix(const char *s, size_t len, CommentList *cl) {
  typedef struct {
    int brace_depth;
    int return_mode;
  } NixInterp;
  static const unsigned char mode_stops[256] = {
    ['#'] = 1, ['/'] = 1, ['{'] = 1, ['}'] = 1, ['"'] = 1 | 2, ['\\'] = 2, ['$'] = 2 | 4, ['\''] = 1 | 4,
  };
  NixInterp stack[64];
  int top = 0;
  int mode = 0;
  size_t i = 0;

  while (i < len) {
    while (i < len && !(mode_stops[(unsigned char)s[i]] & (1 << mode))) i++;
    if (i == len) break;
    if (mode == 1) {
      if (s[i] == '\\') {
        i += (i + 1 < len) ? 2 : 1;
      } else if (s[i] == '$' && i + 1 < len && s[i + 1] == '{') {
        i += 2;
        if (top < 64) {
          stack[top].brace_depth = 0;
          stack[top].return_mode = 1;
          top++;
        }
        mode = 0;
      } else if (s[i] == '"') {
        i++;
        mode = 0;
      } else {
        i++;
      }
      continue;
    }
    if (mode == 2) {
      if (s[i] == '\'' && i + 1 < len && s[i + 1] == '\'') {
        if (i + 2 < len && s[i + 2] == '\'') {
          i += 3;
        } else if (i + 2 < len && s[i + 2] == '$') {
          i += 3;
        } else if (i + 2 < len && s[i + 2] == '\\') {
          i += (i + 3 < len) ? 4 : 3;
        } else {
          i += 2;
          mode = 0;
        }
      } else if (s[i] == '$' && i + 1 < len && s[i + 1] == '{') {
        i += 2;
        if (top < 64) {
          stack[top].brace_depth = 0;
          stack[top].return_mode = 2;
          top++;
        }
        mode = 0;
      } else {
        i++;
      }
      continue;
    }

    char c = s[i];
    if (c == '#') {
      size_t end = eol_pos(s, len, i + 1);
      clist_push(cl, s, i, end);
      i = end;
    } else if (c == '/' && i + 1 < len && s[i + 1] == '*') {
      size_t start = i;
      i += 2;
      while (i < len) {
        if (s[i] == '*' && i + 1 < len && s[i + 1] == '/') {
          i += 2;
          break;
        }
        i++;
      }
      clist_push(cl, s, start, i);
    } else if (c == '"') {
      i++;
      mode = 1;
    } else if (c == '\'' && i + 1 < len && s[i + 1] == '\'') {
      i += 2;
      mode = 2;
    } else if (c == '{' && top > 0) {
      stack[top - 1].brace_depth++;
      i++;
    } else if (c == '}' && top > 0) {
      if (stack[top - 1].brace_depth > 0) {
        stack[top - 1].brace_depth--;
      } else {
        mode = stack[--top].return_mode;
      }
      i++;
    } else {
      i++;
    }
  }
}

static bool is_py_prefix(char c) {
  return c == 'r' || c == 'R' || c == 'u' || c == 'U' || c == 'f' || c == 'F' || c == 'b' || c == 'B';
}

static void scan_python(const char *s, size_t len, CommentList *cl) {
  size_t i = 0;
  while (i < len) {
    char c = s[i];
    if (c == '#') {
      size_t end = eol_pos(s, len, i + 1);
      clist_push(cl, s, i, end);
      i = end;
      continue;
    }
    size_t qpos = i;
    if ((i == 0 || !is_ident_char((unsigned char)s[i - 1])) && is_py_prefix(c)) {
      if (i + 1 < len && (s[i + 1] == '"' || s[i + 1] == '\'')) {
        qpos = i + 1;
      } else if (i + 2 < len && is_py_prefix(s[i + 1]) && (s[i + 2] == '"' || s[i + 2] == '\'')) {
        qpos = i + 2;
      }
    }
    if (s[qpos] == '"' || s[qpos] == '\'') {
      char q = s[qpos];
      if (qpos + 2 < len && s[qpos + 1] == q && s[qpos + 2] == q) {
        i = qpos + 3;
        while (i < len) {
          if (s[i] == '\\') {
            i += (i + 1 < len) ? 2 : 1;
          } else if (i + 2 < len && s[i] == q && s[i + 1] == q && s[i + 2] == q) {
            i += 3;
            break;
          } else {
            i++;
          }
        }
      } else {
        i = skip_quoted_escape(s, len, qpos, q, false);
      }
      continue;
    }
    i++;
  }
}

static bool bash_comment_prev(unsigned char c, bool at_start) {
  if (at_start) return true;
  return c == ' ' || c == '\t' || c == '\n' || c == '\r' ||
         c == ';' || c == '&' || c == '|' || c == '(' || c == ')' || c == '`';
}

static void scan_bash(const char *s, size_t len, CommentList *cl) {
  typedef struct {
    char kind;
    int arith_depth;
  } Frame;
  Frame stack[64];
  int top = 0;
  char prev = '\n';
  bool has_prev = false;
  bool pending_hd = false;
  char hd_delim[128];
  size_t hd_dlen = 0;
  bool hd_strip_tabs = false;
  size_t i = 0;

  while (i < len) {
    char cur_mode = top > 0 ? stack[top - 1].kind : 'N';
    if (cur_mode == 'D') {
      char c = s[i];
      if (c == '\\') {
        i += (i + 1 < len) ? 2 : 1;
      } else if (c == '"') {
        top--;
        i++;
        prev = '"';
        has_prev = true;
      } else if (c == '$' && i + 1 < len && s[i + 1] == '(') {
        if (i + 2 < len && s[i + 2] == '(') {
          if (top < 64) {
            stack[top].kind = 'A';
            stack[top].arith_depth = 0;
            top++;
          }
          i += 3;
        } else {
          if (top < 64) {
            stack[top].kind = 'P';
            stack[top].arith_depth = 0;
            top++;
          }
          i += 2;
        }
        prev = '(';
        has_prev = true;
      } else if (c == '`') {
        if (top < 64) {
          stack[top].kind = 'B';
          stack[top].arith_depth = 0;
          top++;
        }
        i++;
        prev = '`';
        has_prev = true;
      } else {
        i++;
      }
      continue;
    }

    char c = s[i];
    char c2 = (i + 1 < len) ? s[i + 1] : '\0';

    if (c == '\n') {
      i++;
      prev = '\n';
      has_prev = true;
      if (pending_hd) {
        pending_hd = false;
        size_t after = 0;
        if (find_heredoc_end(s, len, i, hd_delim, hd_dlen, hd_strip_tabs, &after)) {
          i = after;
        }
      }
      continue;
    }

    if (c == '\\') {
      i += (i + 1 < len) ? 2 : 1;
      prev = 'x';
      has_prev = true;
      continue;
    }

    if (c == '#' && bash_comment_prev((unsigned char)prev, !has_prev)) {
      size_t end = eol_pos(s, len, i + 1);
      clist_push(cl, s, i, end);
      i = end;
      prev = '#';
      has_prev = true;
      continue;
    }

    if (c == '\'') {
      i++;
      while (i < len && s[i] != '\'') i++;
      if (i < len) i++;
      prev = '\'';
      has_prev = true;
      continue;
    }

    if (c == '$' && c2 == '\'') {
      i = skip_quoted_escape(s, len, i + 1, '\'', true);
      prev = '\'';
      has_prev = true;
      continue;
    }

    if (c == '"') {
      if (top < 64) {
        stack[top].kind = 'D';
        stack[top].arith_depth = 0;
        top++;
      }
      i++;
      prev = '"';
      has_prev = true;
      continue;
    }

    if (c == '$' && c2 == '(') {
      if (i + 2 < len && s[i + 2] == '(') {
        if (top < 64) {
          stack[top].kind = 'A';
          stack[top].arith_depth = 0;
          top++;
        }
        i += 3;
      } else {
        if (top < 64) {
          stack[top].kind = 'P';
          stack[top].arith_depth = 0;
          top++;
        }
        i += 2;
      }
      prev = '(';
      has_prev = true;
      continue;
    }

    if (c == '(' && cur_mode == 'A') {
      stack[top - 1].arith_depth++;
      i++;
      prev = '(';
      has_prev = true;
      continue;
    }

    if (c == ')' && cur_mode == 'A') {
      if (stack[top - 1].arith_depth > 0) {
        stack[top - 1].arith_depth--;
        i++;
      } else if (c2 == ')') {
        top--;
        i += 2;
      } else {
        i++;
      }
      prev = ')';
      has_prev = true;
      continue;
    }

    if (c == '(') {
      if (top < 64) {
        stack[top].kind = 'P';
        stack[top].arith_depth = 0;
        top++;
      }
      i++;
      prev = '(';
      has_prev = true;
      continue;
    }

    if (c == ')' && cur_mode == 'P') {
      top--;
      i++;
      prev = ')';
      has_prev = true;
      continue;
    }

    if (c == '`') {
      if (cur_mode == 'B') {
        top--;
      } else if (top < 64) {
        stack[top].kind = 'B';
        stack[top].arith_depth = 0;
        top++;
      }
      i++;
      prev = '`';
      has_prev = true;
      continue;
    }

    if (c == '<' && c2 == '<' && cur_mode != 'A' && !(i + 2 < len && s[i + 2] == '<')) {
      size_t j = i + 2;
      bool strip_tabs = false;
      if (j < len && s[j] == '-') {
        strip_tabs = true;
        j++;
      }
      while (j < len && (s[j] == ' ' || s[j] == '\t')) j++;
      size_t dlen = 0;
      char qch = 0;
      if (j < len && (s[j] == '\'' || s[j] == '"')) {
        qch = s[j++];
        while (j < len && s[j] != qch && s[j] != '\n') {
          if (dlen + 1 < sizeof(hd_delim)) hd_delim[dlen++] = s[j];
          j++;
        }
        if (j < len && s[j] == qch) j++;
        else dlen = 0;
      } else {
        while (j < len && s[j] != ' ' && s[j] != '\t' && s[j] != '\n' && s[j] != '\r' &&
               s[j] != ';' && s[j] != '&' && s[j] != '|' && s[j] != ')' && s[j] != '<' && s[j] != '>') {
          if (s[j] == '\'' || s[j] == '"') {
            char qc = s[j++];
            while (j < len && s[j] != qc && s[j] != '\n') {
              if (dlen + 1 < sizeof(hd_delim)) hd_delim[dlen++] = s[j];
              j++;
            }
            if (j < len && s[j] == qc) j++;
          } else if (s[j] == '\\' && j + 1 < len) {
            j++;
            if (dlen + 1 < sizeof(hd_delim)) hd_delim[dlen++] = s[j++];
          } else {
            if (dlen + 1 < sizeof(hd_delim)) hd_delim[dlen++] = s[j];
            j++;
          }
        }
      }
      if (dlen > 0 && !pending_hd) {
        pending_hd = true;
        hd_dlen = dlen;
        hd_strip_tabs = strip_tabs;
      }
      i = j;
      prev = 'x';
      has_prev = true;
      continue;
    }

    prev = c;
    has_prev = true;
    i++;
  }
}

static char matching_delim(char c) {
  if (c == '(') return ')';
  if (c == '[') return ']';
  if (c == '{') return '}';
  if (c == '<') return '>';
  return c;
}

static void scan_ruby(const char *s, size_t len, CommentList *cl) {
  typedef struct {
    int brace_depth;
    char close_char;
  } Interp;
  Interp stack[64];
  int top = 0;
  bool can_regex = true;
  size_t i = 0;

  while (i < len) {
    char c = s[i];
    if ((i == 0 || s[i - 1] == '\n') && i + 6 <= len && memcmp(s + i, "=begin", 6) == 0 &&
        (i + 6 == len || s[i + 6] == ' ' || s[i + 6] == '\t' || s[i + 6] == '\r' || s[i + 6] == '\n')) {
      size_t start = i;
      i += 6;
      while (i < len) {
        if (s[i] == '\n') {
          i++;
          if (i + 4 <= len && memcmp(s + i, "=end", 4) == 0 &&
              (i + 4 == len || s[i + 4] == ' ' || s[i + 4] == '\t' || s[i + 4] == '\r' || s[i + 4] == '\n')) {
            i = eol_pos(s, len, i + 4);
            break;
          }
        } else {
          i++;
        }
      }
      clist_push(cl, s, start, i);
      continue;
    }

    if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f') {
      i++;
      continue;
    }

    if (c == '#') {
      size_t end = eol_pos(s, len, i + 1);
      clist_push(cl, s, i, end);
      i = end;
      continue;
    }

    if (c == '/' && can_regex) {
      i++;
      while (i < len) {
        if (s[i] == '\\') {
          i += (i + 1 < len) ? 2 : 1;
        } else if (s[i] == '/' ) {
          i++;
          while (i < len && ((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= 'A' && s[i] <= 'Z'))) i++;
          break;
        } else {
          i++;
        }
      }
      can_regex = false;
      continue;
    }

    if (c == '"') {
      i++;
      while (i < len) {
        if (s[i] == '\\') {
          i += (i + 1 < len) ? 2 : 1;
        } else if (s[i] == '#' && i + 1 < len && s[i + 1] == '{') {
          i += 2;
          if (top < 64) {
            stack[top].brace_depth = 0;
            stack[top].close_char = '"';
            top++;
          }
          can_regex = true;
          goto rb_interp_entered;
        } else if (s[i] == '"') {
          i++;
          break;
        } else {
          i++;
        }
      }
      can_regex = false;
    rb_interp_entered:
      continue;
    }

    if (c == '\'') {
      i++;
      while (i < len) {
        if (s[i] == '\\' && i + 1 < len && (s[i + 1] == '\\' || s[i + 1] == '\'')) {
          i += 2;
        } else if (s[i] == '\'') {
          i++;
          break;
        } else {
          i++;
        }
      }
      can_regex = false;
      continue;
    }

    if (c == '%' && i + 1 < len) {
      size_t j = i + 1;
      char tag = s[j];
      if (tag == 'q' || tag == 'Q' || tag == 'w' || tag == 'W' || tag == 'i' ||
          tag == 'I' || tag == 'r' || tag == 'x' || tag == 's') {
        j++;
      }
      if (j < len && !is_ident_char((unsigned char)s[j]) && s[j] != ' ' && s[j] != '\t' && s[j] != '\n') {
        char open = s[j++];
        char close = matching_delim(open);
        int depth = 1;
        while (j < len && depth > 0) {
          if (s[j] == '\\') {
            j += (j + 1 < len) ? 2 : 1;
          } else if (open != close && s[j] == open) {
            depth++;
            j++;
          } else if (s[j] == close) {
            depth--;
            j++;
          } else {
            j++;
          }
        }
        i = j;
        can_regex = false;
        continue;
      }
    }

    if (c == '{' && top > 0) {
      stack[top - 1].brace_depth++;
      i++;
      can_regex = true;
      continue;
    }

    if (c == '}' && top > 0) {
      if (stack[top - 1].brace_depth > 0) {
        stack[top - 1].brace_depth--;
        i++;
        can_regex = true;
        continue;
      }
      char q = stack[--top].close_char;
      i++;
      while (i < len) {
        if (s[i] == '\\') {
          i += (i + 1 < len) ? 2 : 1;
        } else if (s[i] == '#' && i + 1 < len && s[i + 1] == '{') {
          i += 2;
          if (top < 64) {
            stack[top].brace_depth = 0;
            stack[top].close_char = q;
            top++;
          }
          can_regex = true;
          break;
        } else if (s[i] == q) {
          i++;
          can_regex = false;
          break;
        } else {
          i++;
        }
      }
      continue;
    }

    if (c == '<' && i + 1 < len && s[i + 1] == '<') {
      size_t j = i + 2;
      bool strip = false;
      if (j < len && (s[j] == '-' || s[j] == '~')) {
        strip = true;
        j++;
      }
      char qch = 0;
      if (j < len && (s[j] == '\'' || s[j] == '"' || s[j] == '`')) qch = s[j++];
      size_t ds = j;
      while (j < len && is_ident_char((unsigned char)s[j])) j++;
      size_t dlen = j - ds;
      if (dlen > 0 && (!qch || (j < len && s[j] == qch))) {
        size_t after_nl = j;
        while (after_nl < len && s[after_nl] != '\n') after_nl++;
        if (after_nl < len) {
          size_t after = 0;
          if (find_heredoc_end(s, len, after_nl + 1, s + ds, dlen, strip, &after)) {
            i = after;
            can_regex = false;
            continue;
          }
        }
      }
    }

    if (is_ident_char((unsigned char)c)) {
      while (i < len && is_ident_char((unsigned char)s[i])) i++;
      can_regex = false;
      continue;
    }

    can_regex = (c != ')' && c != ']');
    i++;
  }
}

static int lua_long_open(const char *s, size_t len, size_t pos, size_t *after_open) {
  if (pos >= len || s[pos] != '[') return -1;
  size_t j = pos + 1;
  int eq = 0;
  while (j < len && s[j] == '=') {
    eq++;
    j++;
  }
  if (j < len && s[j] == '[') {
    *after_open = j + 1;
    return eq;
  }
  return -1;
}

static size_t lua_long_close(const char *s, size_t len, size_t i, int eq) {
  while (i < len) {
    if (s[i] == ']') {
      int k = 0;
      while (k < eq && i + 1 + (size_t)k < len && s[i + 1 + (size_t)k] == '=') k++;
      if (k == eq && i + 1 + (size_t)k < len && s[i + 1 + (size_t)k] == ']') {
        return i + 2 + (size_t)k;
      }
    }
    i++;
  }
  return len;
}

static void scan_lua(const char *s, size_t len, CommentList *cl) {
  size_t i = 0;
  while (i < len) {
    char c = s[i];
    if (c == '-' && i + 1 < len && s[i + 1] == '-') {
      size_t start = i;
      size_t after_open = 0;
      int eq = lua_long_open(s, len, i + 2, &after_open);
      if (eq >= 0) {
        i = lua_long_close(s, len, after_open, eq);
        clist_push(cl, s, start, i);
      } else {
        size_t end = eol_pos(s, len, i + 2);
        clist_push(cl, s, start, end);
        i = end;
      }
      continue;
    }
    if (c == '[') {
      size_t after_open = 0;
      int eq = lua_long_open(s, len, i, &after_open);
      if (eq >= 0) {
        i = lua_long_close(s, len, after_open, eq);
        continue;
      }
    }
    if (c == '"' || c == '\'') {
      i = skip_quoted_escape(s, len, i, c, false);
      continue;
    }
    i++;
  }
}

static void scan_elixir(const char *s, size_t len, CommentList *cl) {
  size_t i = 0;
  while (i < len) {
    char c = s[i];
    if (c == '#') {
      size_t end = eol_pos(s, len, i + 1);
      clist_push(cl, s, i, end);
      i = end;
      continue;
    }
    if (c == '~' && i + 2 < len && ((s[i + 1] >= 'a' && s[i + 1] <= 'z') || (s[i + 1] >= 'A' && s[i + 1] <= 'Z'))) {
      bool esc = (s[i + 1] >= 'a' && s[i + 1] <= 'z');
      char d = s[i + 2];
      if ((d == '"' || d == '\'') && i + 4 < len && s[i + 3] == d && s[i + 4] == d) {
        i += 5;
        while (i < len) {
          if (esc && s[i] == '\\') {
            i += (i + 1 < len) ? 2 : 1;
          } else if (i + 2 < len && s[i] == d && s[i + 1] == d && s[i + 2] == d) {
            i += 3;
            break;
          } else {
            i++;
          }
        }
        continue;
      }
      if (d == '(' || d == '[' || d == '{' || d == '<' || d == '|' || d == '/' || d == '"' || d == '\'') {
        char close = matching_delim(d);
        i += 3;
        while (i < len) {
          if (esc && s[i] == '\\') {
            i += (i + 1 < len) ? 2 : 1;
          } else if (s[i] == close) {
            i++;
            break;
          } else {
            i++;
          }
        }
        continue;
      }
    }
    if ((c == '"' || c == '\'') && i + 2 < len && s[i + 1] == c && s[i + 2] == c) {
      i += 3;
      while (i < len) {
        if (s[i] == '\\') {
          i += (i + 1 < len) ? 2 : 1;
        } else if (i + 2 < len && s[i] == c && s[i + 1] == c && s[i + 2] == c) {
          i += 3;
          break;
        } else {
          i++;
        }
      }
      continue;
    }
    if (c == '"' || c == '\'') {
      i = skip_quoted_escape(s, len, i, c, true);
      continue;
    }
    i++;
  }
}

static bool is_hs_symbol(unsigned char c) {
  return strchr("!#$%&*+./<=>?@\\^|-~:", (int)c) != NULL;
}

static void scan_haskell(const char *s, size_t len, CommentList *cl) {
  size_t i = 0;
  while (i < len) {
    char c = s[i];
    if (c == '{' && i + 1 < len && s[i + 1] == '-') {
      size_t start = i;
      i += 2;
      int depth = 1;
      while (i < len && depth > 0) {
        if (s[i] == '{' && i + 1 < len && s[i + 1] == '-') {
          depth++;
          i += 2;
        } else if (s[i] == '-' && i + 1 < len && s[i + 1] == '}') {
          depth--;
          i += 2;
        } else {
          i++;
        }
      }
      clist_push(cl, s, start, i);
      continue;
    }
    if (c == '-' && i + 1 < len && s[i + 1] == '-') {
      bool prev_sym = (i > 0 && is_hs_symbol((unsigned char)s[i - 1]));
      size_t j = i + 2;
      while (j < len && s[j] == '-') j++;
      bool next_sym = (j < len && is_hs_symbol((unsigned char)s[j]));
      if (!prev_sym && !next_sym) {
        size_t end = eol_pos(s, len, j);
        clist_push(cl, s, i, end);
        i = end;
        continue;
      }
      i = j;
      continue;
    }
    if (c == '"') {
      i = skip_quoted_escape(s, len, i, '"', true);
      continue;
    }
    if (c == '\'') {
      if (i + 1 < len && s[i + 1] == '\\') {
        i += 2;
        while (i < len && s[i] != '\'' && s[i] != '\n') {
          if (s[i] == '\\' && i + 1 < len) i += 2;
          else i++;
        }
        if (i < len && s[i] == '\'') i++;
      } else if (i + 1 < len && s[i + 1] != '\'' && s[i + 1] != '\n') {
        uint32_t cp = 0;
        size_t step = utf8_decode(s + i + 1, len - (i + 1), &cp);
        if (i + 1 + step < len && s[i + 1 + step] == '\'') {
          i = i + 2 + step;
        } else {
          i++;
        }
      } else {
        i++;
      }
      continue;
    }
    i++;
  }
}

static void scan_yaml(const char *s, size_t len, CommentList *cl) {
  size_t i = 0;
  size_t line_start = 0;
  while (i < len) {
    char c = s[i];
    if (c == '\n') {
      i++;
      line_start = i;
      continue;
    }
    if (c == '#' && (i == 0 || s[i - 1] == '\n' || s[i - 1] == ' ' || s[i - 1] == '\t')) {
      size_t end = eol_pos(s, len, i + 1);
      clist_push(cl, s, i, end);
      i = end;
      continue;
    }
    if (c == '\'') {
      i++;
      while (i < len) {
        if (s[i] == '\'') {
          if (i + 1 < len && s[i + 1] == '\'') {
            i += 2;
            continue;
          }
          i++;
          break;
        }
        i++;
      }
      continue;
    }
    if (c == '"') {
      i = skip_quoted_escape(s, len, i, '"', true);
      continue;
    }
    if ((c == '|' || c == '>') && i > line_start) {
      size_t p = i - 1;
      while (p > line_start && (s[p] == ' ' || s[p] == '\t')) p--;
      bool after_ind = (s[p] == ':' || s[p] == '-');
      if (after_ind) {
        size_t j = i + 1;
        int explicit_ind = 0;
        while (j < len && (s[j] == '+' || s[j] == '-' || (s[j] >= '1' && s[j] <= '9'))) {
          if (s[j] >= '1' && s[j] <= '9') explicit_ind = s[j] - '0';
          j++;
        }
        while (j < len && (s[j] == ' ' || s[j] == '\t')) j++;
        if (j < len && s[j] == '#') {
          size_t cend = eol_pos(s, len, j + 1);
          clist_push(cl, s, j, cend);
          j = cend;
        }
        if (j < len && s[j] == '\r') j++;
        if (j < len && s[j] == '\n') {
          size_t parent_indent = 0;
          while (line_start + parent_indent < len && s[line_start + parent_indent] == ' ') parent_indent++;
          size_t min_indent = explicit_ind > 0 ? parent_indent + (size_t)explicit_ind : 0;
          i = j + 1;
          while (i < len) {
            size_t ls = i;
            size_t ind = 0;
            while (i < len && s[i] == ' ') {
              ind++;
              i++;
            }
            if (i < len && (s[i] == '\n' || s[i] == '\r')) {
              if (s[i] == '\r') i++;
              if (i < len && s[i] == '\n') i++;
              continue;
            }
            if (i >= len) break;
            if (min_indent == 0) {
              if (ind <= parent_indent) {
                i = ls;
                line_start = ls;
                break;
              }
              min_indent = ind;
            } else if (ind < min_indent) {
              i = ls;
              line_start = ls;
              break;
            }
            while (i < len && s[i] != '\n') i++;
            if (i < len) i++;
          }
          continue;
        }
      }
    }
    i++;
  }
}

static bool ascii_ieq_n(const char *a, const char *b, size_t n) {
  for (size_t i = 0; i < n; i++) {
    unsigned char ca = (unsigned char)a[i];
    unsigned char cb = (unsigned char)b[i];
    if (tolower(ca) != tolower(cb)) return false;
  }
  return true;
}

static void scan_html(const char *s, size_t len, CommentList *cl) {
  size_t i = 0;
  while (i < len) {
    if (s[i] == '<') {
      if (i + 3 < len && memcmp(s + i, "<!--", 4) == 0) {
        size_t start = i;
        i += 4;
        while (i < len) {
          if (i + 2 < len && memcmp(s + i, "-->", 3) == 0) {
            i += 3;
            break;
          }
          i++;
        }
        clist_push(cl, s, start, i);
        continue;
      }
      const char *raw_tag = NULL;
      size_t raw_len = 0;
      if (i + 7 <= len && ascii_ieq_n(s + i, "<script", 7) &&
          (i + 7 == len || !is_ident_char((unsigned char)s[i + 7]))) {
        raw_tag = "</script>";
        raw_len = 9;
      } else if (i + 6 <= len && ascii_ieq_n(s + i, "<style", 6) &&
                 (i + 6 == len || !is_ident_char((unsigned char)s[i + 6]))) {
        raw_tag = "</style>";
        raw_len = 8;
      }
      i++;
      bool self_close = false;
      while (i < len) {
        if (s[i] == '"' || s[i] == '\'') {
          char q = s[i++];
          while (i < len && s[i] != q) i++;
          if (i < len) i++;
        } else if (s[i] == '>') {
          self_close = (i > 0 && s[i - 1] == '/');
          i++;
          break;
        } else {
          i++;
        }
      }
      if (raw_tag && !self_close) {
        while (i < len) {
          if (i + raw_len <= len && ascii_ieq_n(s + i, raw_tag, raw_len)) {
            i += raw_len;
            break;
          }
          i++;
        }
      }
      continue;
    }
    i++;
  }
}

static void scan_css(const char *s, size_t len, CommentList *cl) {
  size_t i = 0;
  while (i < len) {
    char c = s[i];
    if (c == '/' && i + 1 < len && s[i + 1] == '*') {
      size_t start = i;
      i += 2;
      while (i < len) {
        if (s[i] == '*' && i + 1 < len && s[i + 1] == '/') {
          i += 2;
          break;
        }
        i++;
      }
      clist_push(cl, s, start, i);
      continue;
    }
    if (c == '"' || c == '\'') {
      i = skip_quoted_escape(s, len, i, c, false);
      continue;
    }
    i++;
  }
}

typedef struct {
  size_t at;
  uint32_t line;
  uint32_t col;
} TextPos;

static void advance_to(TextPos *p, const char *src, size_t end) {
  while (p->at < end) {
    const char *nl = memchr(src + p->at, '\n', end - p->at);
    if (!nl) break;
    p->at = (size_t)(nl - src) + 1;
    p->line++;
    p->col = 0;
  }
  for (; p->at < end; p->at++) p->col += ((unsigned char)src[p->at] & 0xC0u) != 0x80u;
}

static void compute_positions(const char *src, size_t len, CommentList *cl) {
  TextPos p = { 0 };
  for (size_t idx = 0; idx < cl->len; idx++) {
    Comment *c = &cl->items[idx];
    advance_to(&p, src, c->start < len ? c->start : len);
    c->start_line = p.line;
    c->start_col = p.col;
    advance_to(&p, src, c->end < len ? c->end : len);
    c->end_line = p.line;
    c->end_col = p.col;
  }
}

static void scan_comments(Lang lang, const char *src, size_t len, CommentList *cl) {
  clist_init(cl);
  if (len == 0 || lang == LANG_NONE) return;
  switch (lang) {
    case LANG_NIX: scan_nix(src, len, cl); break;
    case LANG_PY: scan_python(src, len, cl); break;
    case LANG_BASH: scan_bash(src, len, cl); break;
    case LANG_RB: scan_ruby(src, len, cl); break;
    case LANG_LUA: scan_lua(src, len, cl); break;
    case LANG_EX: scan_elixir(src, len, cl); break;
    case LANG_HS: scan_haskell(src, len, cl); break;
    case LANG_YAML: scan_yaml(src, len, cl); break;
    case LANG_HTML: scan_html(src, len, cl); break;
    case LANG_CSS: scan_css(src, len, cl); break;
    default: scan_c_like(lang, src, len, cl); break;
  }
  compute_positions(src, len, cl);
}

static bool skip_js_ws_ptr(const char **p, const char *end) {
  size_t count = 0;
  while (*p < end) {
    size_t step = is_js_space_at(*p, (size_t)(end - *p));
    if (step == 0 || **p == '\n' || **p == '\r') break;
    *p += step;
    count++;
  }
  return count > 0;
}

static bool match_line_directive(const char *line, size_t len) {
  const char *end = line + len;
  if (len >= 5 && memcmp(line, "//go:", 5) == 0) {
    const char *p = line + 5;
    if (p < end && *p >= 'a' && *p <= 'z') {
      while (p < end && *p >= 'a' && *p <= 'z') p++;
      if (p == end || *p == ' ') return true;
    }
  }
  if (len >= 10 && memcmp(line, "// +build ", 10) == 0) return true;
  if (len >= 3 && memcmp(line, "///", 3) == 0) {
    const char *p = line + 3;
    skip_js_ws_ptr(&p, end);
    static const char *const tags[] = { "<reference", "<amd-module", "<amd-dependency" };
    for (size_t t = 0; t < 3; t++) {
      size_t tl = strlen(tags[t]);
      if ((size_t)(end - p) > tl && memcmp(p, tags[t], tl) == 0) {
        size_t ws = is_js_space_at(p + tl, (size_t)(end - (p + tl)));
        if (ws > 0) return true;
      }
    }
  }
  if ((len >= 2 && memcmp(line, "//", 2) == 0) || (len >= 2 && memcmp(line, "/*", 2) == 0)) {
    const char *p = line + 2;
    if (line[1] == '*' && p < end && *p == '*') p++;
    skip_js_ws_ptr(&p, end);
    if (p < end && *p == '@') {
      p++;
      static const char *const pragmas[] = {
        "vitest-environment", "jest-environment", "jsxImportSource",
        "jsxFrag", "jsxRuntime", "jsx"
      };
      for (size_t k = 0; k < 6; k++) {
        size_t pl = strlen(pragmas[k]);
        if ((size_t)(end - p) >= pl && memcmp(p, pragmas[k], pl) == 0) {
          p += pl;
          if (skip_js_ws_ptr(&p, end)) {
            if (p < end && is_js_space_at(p, (size_t)(end - p)) == 0) {
              while (p < end && is_js_space_at(p, (size_t)(end - p)) == 0) p++;
              skip_js_ws_ptr(&p, end);
              if (end - p == 2 && memcmp(p, "*/", 2) == 0) p += 2;
              if (p == end) return true;
            }
          }
          break;
        }
      }
    }
  }
  if (len >= 1 && line[0] == '#') {
    const char *p = line + 1;
    skip_js_ws_ptr(&p, end);
    if (end - p >= 3 && memcmp(p, "-*-", 3) == 0) {
      p += 3;
      skip_js_ws_ptr(&p, end);
      if (end - p >= 6 && memcmp(p, "coding", 6) == 0) {
        p += 6;
        if (p < end && (*p == ':' || *p == '=')) {
          p++;
          skip_js_ws_ptr(&p, end);
          size_t enc = 0;
          while (p < end) {
            if (*p == '-' || *p == '.') {
              p++;
              enc++;
              continue;
            }
            uint32_t cp = 0;
            size_t step = utf8_decode(p, (size_t)(end - p), &cp);
            if (is_word_cp(cp)) {
              p += step;
              enc++;
              continue;
            }
            break;
          }
          if (enc > 0) {
            skip_js_ws_ptr(&p, end);
            if (end - p == 3 && memcmp(p, "-*-", 3) == 0) return true;
          }
        }
      }
    } else {
      const char *q = p;
      if (end - q >= 2 && memcmp(q, "en", 2) == 0) q += 2;
      if (end - q >= 6 && memcmp(q, "coding", 6) == 0) {
        q += 6;
        if (q < end && (*q == ':' || *q == '=')) {
          q++;
          skip_js_ws_ptr(&q, end);
          size_t enc = 0;
          while (q < end) {
            if (*q == '-' || *q == '.') {
              q++;
              enc++;
              continue;
            }
            uint32_t cp = 0;
            size_t step = utf8_decode(q, (size_t)(end - q), &cp);
            if (is_word_cp(cp)) {
              q += step;
              enc++;
              continue;
            }
            break;
          }
          if (enc > 0 && q == end) return true;
        }
      }
    }
  }
  if ((len == 28 && memcmp(line, "# frozen_string_literal: true", 28) == 0) ||
      (len == 29 && memcmp(line, "# frozen_string_literal: false", 29) == 0)) {
    return true;
  }
  if (len > 23 && memcmp(line, "// swift-tools-version:", 23) == 0) {
    const char *p = line + 23;
    skip_js_ws_ptr(&p, end);
    size_t d = 0;
    while (p < end && ((*p >= '0' && *p <= '9') || *p == '.')) {
      p++;
      d++;
    }
    if (d > 0 && p == end) return true;
  }
  if (len >= 12 && memcmp(line, "# shellcheck", 12) == 0) {
    if (len == 12 || !is_ident_char((unsigned char)line[12])) return true;
  }
  return false;
}

static bool is_directive(const char *s, size_t len) {
  size_t i = 0;
  for (;;) {
    size_t j = i;
    while (j < len && s[j] != '\n') j++;
    if (match_line_directive(s + i, j - i)) return true;
    if (j >= len) break;
    i = j + 1;
  }
  return false;
}

static bool is_script_block_start(const char *s, size_t len) {
  size_t i = 0;
  for (;;) {
    size_t j = i;
    while (j < len && s[j] != '\n') j++;
    size_t llen = j - i;
    const char *l = s + i;
    if (llen > 6 && memcmp(l, "# /// ", 6) == 0 && l[6] >= 'a' && l[6] <= 'z') {
      bool ok = true;
      for (size_t k = 7; k < llen; k++) {
        char c = l[k];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) {
          ok = false;
          break;
        }
      }
      if (ok) return true;
    }
    if (j >= len) break;
    i = j + 1;
  }
  return false;
}

static bool is_script_block_end(const char *s, size_t len) {
  return len == 5 && memcmp(s, "# ///", 5) == 0;
}

static void filter_code_comments(const CommentList *in, CommentList *out) {
  clist_init(out);
  bool in_block = false;
  for (size_t i = 0; i < in->len; i++) {
    const Comment *c = &in->items[i];
    if (c->start == 0 && strncmp(c->text, "#!", 2) == 0) continue;
    size_t l = strlen(c->text);
    if (l > 0 && c->text[l - 1] == '\n') l--;
    if (l > 0 && c->text[l - 1] == ' ') l--;
    if (in_block) {
      if (is_script_block_end(c->text, l)) in_block = false;
    } else if (is_script_block_start(c->text, l)) {
      in_block = true;
    } else if (!is_directive(c->text, l)) {
      if (out->len == out->cap) {
        out->cap = out->cap ? out->cap * 2 : 16;
        out->items = xrealloc(out->items, out->cap * sizeof(Comment));
      }
      Comment copy = *c;
      copy.text = xstrdup(c->text);
      out->items[out->len++] = copy;
    }
  }
}

static char *norm_ws(const char *s) {
  size_t len = strlen(s);
  Buf b;
  buf_init(&b);
  size_t i = 0;
  bool prev_space = true;
  while (i < len) {
    size_t ws = is_js_space_at(s + i, len - i);
    if (ws > 0) {
      if (!prev_space) {
        buf_putc(&b, ' ');
        prev_space = true;
      }
      i += ws;
    } else {
      buf_putc(&b, s[i]);
      prev_space = false;
      i++;
    }
  }
  if (b.len > 0 && b.data[b.len - 1] == ' ') {
    b.data[--b.len] = '\0';
  }
  return buf_take(&b);
}

typedef struct {
  char *key;
  int count;
  bool used;
} TallySlot;

typedef struct {
  TallySlot *slots;
  size_t cap;
  size_t len;
} Tally;

static uint64_t fnv1a(const char *s) {
  uint64_t h = 14695981039346656037ULL;
  for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
    h ^= *p;
    h *= 1099511628211ULL;
  }
  return h;
}

static void tally_init(Tally *t, size_t min_cap) {
  size_t cap = 32;
  while (cap < min_cap * 2) cap *= 2;
  t->slots = xmalloc(cap * sizeof(TallySlot));
  memset(t->slots, 0, cap * sizeof(TallySlot));
  t->cap = cap;
  t->len = 0;
}

static void tally_free(Tally *t) {
  for (size_t i = 0; i < t->cap; i++) {
    if (t->slots[i].used) free(t->slots[i].key);
  }
  free(t->slots);
}

static void tally_rehash(Tally *t) {
  size_t ncap = t->cap * 2;
  TallySlot *ns = xmalloc(ncap * sizeof(TallySlot));
  memset(ns, 0, ncap * sizeof(TallySlot));
  for (size_t i = 0; i < t->cap; i++) {
    if (!t->slots[i].used) continue;
    size_t idx = (size_t)(fnv1a(t->slots[i].key) & (ncap - 1));
    while (ns[idx].used) idx = (idx + 1) & (ncap - 1);
    ns[idx] = t->slots[i];
  }
  free(t->slots);
  t->slots = ns;
  t->cap = ncap;
}

static int *tally_slot(Tally *t, const char *key, bool create) {
  if (create && (t->len + 1) * 2 >= t->cap) tally_rehash(t);
  size_t idx = (size_t)(fnv1a(key) & (t->cap - 1));
  while (t->slots[idx].used) {
    if (strcmp(t->slots[idx].key, key) == 0) return &t->slots[idx].count;
    idx = (idx + 1) & (t->cap - 1);
  }
  if (!create) return NULL;
  t->slots[idx].key = xstrdup(key);
  t->slots[idx].count = 0;
  t->slots[idx].used = true;
  t->len++;
  return &t->slots[idx].count;
}

static void collect_norm_comments(Lang lang, const char *src, size_t len, Tally *out) {
  CommentList raw, code;
  scan_comments(lang, src, len, &raw);
  filter_code_comments(&raw, &code);
  clist_free(&raw);
  tally_init(out, code.len + 4);
  for (size_t i = 0; i < code.len; i++) {
    char *n = norm_ws(code.items[i].text);
    if (n[0] != '\0') {
      int *slot = tally_slot(out, n, true);
      (*slot)++;
    }
    free(n);
  }
  clist_free(&code);
}

static void credit_comments(CommentList *fresh, Tally *pool) {
  size_t keep = 0;
  for (size_t i = 0; i < fresh->len; i++) {
    char *line = norm_ws(fresh->items[i].text);
    int *left = tally_slot(pool, line, false);
    free(line);
    if (left && *left > 0) {
      (*left)--;
      free(fresh->items[i].text);
    } else {
      fresh->items[keep++] = fresh->items[i];
    }
  }
  fresh->len = keep;
}

static size_t utf8_prefix_cps(const char *s, size_t max_cps) {
  size_t len = strlen(s);
  size_t cps = 0;
  size_t i = 0;
  while (i < len && cps < max_cps) {
    uint32_t cp = 0;
    i += utf8_decode(s + i, len - i, &cp);
    cps++;
  }
  return i;
}

static char *report_fresh(const CommentList *fresh, bool show_lines) {
  Buf b;
  buf_init(&b);
  size_t limit = fresh->len < 20 ? fresh->len : 20;
  for (size_t i = 0; i < limit; i++) {
    if (i > 0) buf_putc(&b, '\n');
    buf_put(&b, "  ");
    if (show_lines) buf_printf(&b, "line %u: ", fresh->items[i].start_line + 1);
    char *n = norm_ws(fresh->items[i].text);
    size_t cut = utf8_prefix_cps(n, 160);
    buf_put_n(&b, n, cut);
    free(n);
  }
  if (fresh->len > 20) {
    buf_printf(&b, "\n  and %zu more", fresh->len - 20);
  }
  return buf_take(&b);
}

static void fresh_comments(Lang lang,
                           const char *kept_s, size_t kept_len,
                           const char *proposed_s, size_t proposed_len,
                           CommentList *fresh) {
  CommentList raw;
  scan_comments(lang, proposed_s, proposed_len, &raw);
  filter_code_comments(&raw, fresh);
  clist_free(&raw);
  if (fresh->len == 0) return;
  Tally kept;
  collect_norm_comments(lang, kept_s, kept_len, &kept);
  credit_comments(fresh, &kept);
  tally_free(&kept);
}

static bool write_file(const char *path, const char *s, size_t n) {
  int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
  if (fd < 0) return false;
  bool ok = write_all(fd, s, n);
  return close(fd) == 0 && ok;
}

static void record_baseline(const char *session, const char *path, const char *src, size_t len) {
  if (!session || session[0] == '\0') return;
  char hash[65];
  sha256_hex(path, strlen(path), hash);
  Buf dir, file;
  buf_init(&dir);
  buf_init(&file);
  buf_printf(&dir, "%s/%s", g_baselines, session);
  buf_printf(&file, "%s/%s", dir.data, hash);
  if (!is_file(file.data)) {
    mkdir_p(dir.data);
    write_file(file.data, src, len);
    sha256_hex(src, len, hash);
    hash[64] = '\n';
    buf_put(&file, ".sha256");
    write_file(file.data, hash, sizeof(hash));
  }
  buf_free(&dir);
  buf_free(&file);
}

static int run_status_cmd(const char *const argv[]) {
  pid_t pid = fork();
  if (pid < 0) return -1;
  if (pid == 0) {
    int dn = open("/dev/null", O_RDWR);
    if (dn >= 0) {
      dup2(dn, STDIN_FILENO);
      dup2(dn, STDOUT_FILENO);
      dup2(dn, STDERR_FILENO);
      if (dn > 2) close(dn);
    }
    execvp(argv[0], (char *const *)argv);
    _exit(127);
  }
  int st = 0;
  while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
  return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static char *capture_cmd(const char *const argv[], size_t *out_len, bool *ok_out) {
  int pfd[2];
  if (pipe(pfd) != 0) {
    if (ok_out) *ok_out = false;
    if (out_len) *out_len = 0;
    return xstrdup("");
  }
  pid_t pid = fork();
  if (pid < 0) {
    close(pfd[0]);
    close(pfd[1]);
    if (ok_out) *ok_out = false;
    if (out_len) *out_len = 0;
    return xstrdup("");
  }
  if (pid == 0) {
    close(pfd[0]);
    if (dup2(pfd[1], STDOUT_FILENO) < 0) _exit(127);
    close(pfd[1]);
    int dn = open("/dev/null", O_RDWR);
    if (dn >= 0) {
      dup2(dn, STDIN_FILENO);
      dup2(dn, STDERR_FILENO);
      if (dn > 2) close(dn);
    }
    execvp(argv[0], (char *const *)argv);
    _exit(127);
  }
  close(pfd[1]);
  size_t len = 0;
  char *out = read_fd_all(pfd[0], &len);
  close(pfd[0]);
  int st = 0;
  while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
  if (ok_out) *ok_out = (WIFEXITED(st) && WEXITSTATUS(st) == 0);
  if (out_len) *out_len = len;
  return out;
}

static bool in_work_tree(const char *path) {
  char *dir = path_dirname(path);
  while (!is_dir(dir)) {
    char *up = path_dirname(dir);
    if (strcmp(up, dir) == 0) {
      free(up);
      break;
    }
    free(dir);
    dir = up;
  }
  const char *argv[] = { "git", "-c", NO_FSMONITOR, "-C", dir, "check-ignore", "-q", "--", path, NULL };
  int rc = run_status_cmd(argv);
  free(dir);
  return rc == 1;
}

static char *peek_baseline(const char *session, const char *path, size_t *out_len) {
  if (out_len) *out_len = 0;
  if (!session || session[0] == '\0') return NULL;
  char path_hash[65];
  sha256_hex(path, strlen(path), path_hash);
  Buf snap, sum;
  buf_init(&snap);
  buf_init(&sum);
  buf_printf(&snap, "%s/%s/%s", g_baselines, session, path_hash);
  buf_printf(&sum, "%s.sha256", snap.data);
  char *res = NULL;
  if (is_file(snap.data) && is_file(sum.data)) {
    size_t slen = 0, sum_len = 0;
    char *snap_data = read_file_all(snap.data, &slen);
    char *sum_data = read_file_all(sum.data, &sum_len);
    if (snap_data && sum_data) {
      while (sum_len > 0 && sum_data[sum_len - 1] == '\n') sum_data[--sum_len] = '\0';
      char actual[65];
      sha256_hex(snap_data, slen, actual);
      if (strcmp(actual, sum_data) == 0) {
        res = snap_data;
        if (out_len) *out_len = slen;
        snap_data = NULL;
      }
    }
    free(snap_data);
    free(sum_data);
  }
  buf_free(&snap);
  buf_free(&sum);
  return res;
}

static void credit_restored_comments(CommentList *fresh, Lang lang, const char *path,
                                     const char *disk_s, size_t disk_len, const char *session) {
  if (fresh->len == 0) return;
  size_t base_len = 0;
  char *base_s = peek_baseline(session, path, &base_len);
  if (!base_s) return;
  Tally restored, on_disk_now;
  collect_norm_comments(lang, base_s, base_len, &restored);
  collect_norm_comments(lang, disk_s, disk_len, &on_disk_now);
  free(base_s);
  for (size_t i = 0; i < restored.cap; i++) {
    if (!restored.slots[i].used) continue;
    int *dp = tally_slot(&on_disk_now, restored.slots[i].key, false);
    if (dp) restored.slots[i].count -= *dp;
  }
  credit_comments(fresh, &restored);
  tally_free(&restored);
  tally_free(&on_disk_now);
}

static char *find_repo_root(const char *path) {
  char *dir = path_dirname(path);
  for (;;) {
    Buf git_entry;
    buf_init(&git_entry);
    buf_printf(&git_entry, "%s/.git", dir);
    bool hit = is_dir(git_entry.data) || is_file(git_entry.data);
    buf_free(&git_entry);
    if (hit) return dir;
    char *up = path_dirname(dir);
    if (strcmp(up, dir) == 0) {
      free(up);
      free(dir);
      return NULL;
    }
    free(dir);
    dir = up;
  }
}

static void credit_worktree_comments(CommentList *fresh, Lang lang,
                                     const char *self1, const char *self2,
                                     const char *self_disk, size_t self_disk_len,
                                     const char *session) {
  if (fresh->len == 0) return;
  char *root = find_repo_root(self2 ? self2 : self1);
  if (!root && self2) root = find_repo_root(self1);
  if (!root) return;

  struct stat st1, st2;
  bool has1 = self1 && stat(self1, &st1) == 0;
  bool has2 = self2 && stat(self2, &st2) == 0;

  const char *argv[] = { "git", "-c", NO_FSMONITOR, "-C", root, "ls-files", "-z", NULL };
  size_t ls_len = 0;
  bool ls_ok = false;
  char *ls_out = capture_cmd(argv, &ls_len, &ls_ok);
  if (!ls_ok) {
    free(ls_out);
    free(root);
    return;
  }

  Tally pool;
  tally_init(&pool, 32);
  size_t pos = 0;
  while (pos < ls_len) {
    const char *rel = ls_out + pos;
    size_t rlen = strlen(rel);
    pos += rlen + 1;
    Lang qlang = language_for_path(rel);
    if (rlen == 0 || !same_comment_pool(lang, qlang)) continue;
    Buf qp;
    buf_init(&qp);
    buf_printf(&qp, "%s/%s", root, rel);
    bool is_self = (self1 && strcmp(qp.data, self1) == 0) ||
                   (self2 && strcmp(qp.data, self2) == 0);
    struct stat stq;
    if (!is_self && stat(qp.data, &stq) == 0) {
      if ((has1 && stq.st_dev == st1.st_dev && stq.st_ino == st1.st_ino) ||
          (has2 && stq.st_dev == st2.st_dev && stq.st_ino == st2.st_ino)) {
        is_self = true;
      }
    }
    if (!is_self) {
      size_t dlen = 0, blen = 0;
      char *dsrc = on_disk(qp.data, &dlen);
      char *bsrc = peek_baseline(session, qp.data, &blen);
      Tally td, tb;
      collect_norm_comments(qlang, dsrc, dlen, &td);
      collect_norm_comments(qlang, bsrc ? bsrc : "", bsrc ? blen : 0, &tb);
      free(dsrc);
      free(bsrc);
      for (size_t i = 0; i < td.cap; i++) {
        if (!td.slots[i].used) continue;
        *tally_slot(&pool, td.slots[i].key, true) += td.slots[i].count;
      }
      for (size_t i = 0; i < tb.cap; i++) {
        if (!tb.slots[i].used) continue;
        int *dp = tally_slot(&td, tb.slots[i].key, false);
        int dc = dp ? *dp : 0;
        if (tb.slots[i].count > dc) {
          *tally_slot(&pool, tb.slots[i].key, true) += (tb.slots[i].count - dc);
        }
      }
      tally_free(&td);
      tally_free(&tb);
    }
    buf_free(&qp);
  }
  free(ls_out);
  free(root);

  if (self_disk_len > 0) {
    Tally told;
    collect_norm_comments(lang, self_disk, self_disk_len, &told);
    for (size_t i = 0; i < told.cap; i++) {
      if (!told.slots[i].used) continue;
      int *ps = tally_slot(&pool, told.slots[i].key, false);
      if (ps) *ps -= told.slots[i].count;
    }
    tally_free(&told);
  }

  credit_comments(fresh, &pool);
  tally_free(&pool);
}

static bool is_open(const char *session) {
  if (!session || session[0] == '\0') return false;
  Buf b;
  buf_init(&b);
  buf_printf(&b, "%s/%s", g_grants, session);
  bool ok = is_file(b.data);
  buf_free(&b);
  return ok;
}

static void refuse_markdown(const char *path) {
  if (g_edit || !path) {
    buf_printf(&g_deny, "Markdown edit denied%s%s.\n", path ? ": " : "", path ? path : "");
    return;
  }
  fd_printf(STDERR_FILENO, "doc-lock: %s is Markdown, which stays unchanged outside docs work.\n", path);
}

static void refuse_comments(const char *path, const char *added) {
  if (g_edit || !path) {
    g_comments = true;
    buf_printf(&g_deny, "New or reworded comments denied%s%s:\n%s\n", path ? " in " : "", path ? path : "", added);
    return;
  }
  fd_printf(STDERR_FILENO, "doc-lock: %s gains new or reworded comments:\n%s\n", path, added);
}

static void block_exit(void) {
  if (g_comments) buf_put(&g_deny, "Use names, types, or tests. Leave existing comments unchanged. ");
  buf_put(&g_deny, keep_hint);
  if (g_claude) {
    claude_deny(g_deny.data);
    exit(0);
  }
  fd_printf(STDERR_FILENO, "%s\n", g_deny.data);
  exit(2);
}

static JVal *read_input_json(void) {
  size_t len = 0;
  char *raw = read_fd_all(STDIN_FILENO, &len);
  const char *p = raw;
  while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
  if (*p == '\0') {
    free(raw);
    return NULL;
  }
  JVal *v = jparse(raw);
  free(raw);
  if (!v) {
    fd_printf(STDERR_FILENO, "doc-lock: invalid JSON input\n");
    exit(1);
  }
  return v;
}

static bool prune_old(int fd, int64_t now_ms) {
  DIR *dp = fd < 0 ? NULL : fdopendir(fd);
  if (!dp) {
    if (fd >= 0) close(fd);
    return false;
  }
  struct dirent *ent;
  bool empty = true;
  while ((ent = readdir(dp)) != NULL) {
    if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
    unsigned char type = entry_type(dp, ent);
    struct stat st;
    bool gone = false;
    if (type == DT_DIR) {
      gone = prune_old(openat(fd, ent->d_name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW), now_ms) &&
             unlinkat(fd, ent->d_name, AT_REMOVEDIR) == 0;
    } else if (type == DT_REG && fstatat(fd, ent->d_name, &st, AT_SYMLINK_NOFOLLOW) == 0) {
      int64_t diff = now_ms - (int64_t)st.st_mtime * 1000LL;
      gone = diff >= 0 && (diff / 86400000LL) > 7 && unlinkat(fd, ent->d_name, 0) == 0;
    }
    empty = empty && gone;
  }
  closedir(dp);
  return empty;
}

static char *strip_grant_tags(const char *prompt) {
  Buf step1;
  buf_init(&step1);
  static const char *const cmd_tags[] = {
    "<command-name>", "</command-name>",
    "<command-args>", "</command-args>",
    "<command-message>", "</command-message>"
  };
  size_t plen = strlen(prompt);
  size_t i = 0;
  while (i < plen) {
    bool hit = false;
    for (size_t k = 0; prompt[i] == '<' && k < 6; k++) {
      size_t tl = strlen(cmd_tags[k]);
      if (plen - i >= tl && memcmp(prompt + i, cmd_tags[k], tl) == 0) {
        buf_putc(&step1, ' ');
        i += tl;
        hit = true;
        break;
      }
    }
    if (!hit) buf_putc(&step1, prompt[i++]);
  }

  const char *s = step1.data ? step1.data : "";
  size_t slen = step1.len;
  Buf step2;
  buf_init(&step2);
  i = 0;
  while (i < slen) {
    if (s[i] == '<' && i + 1 < slen && ((s[i + 1] >= 'A' && s[i + 1] <= 'Z') || (s[i + 1] >= 'a' && s[i + 1] <= 'z'))) {
      size_t j = i + 2;
      while (j < slen) {
        if (s[j] == '-') {
          j++;
          continue;
        }
        uint32_t cp = 0;
        size_t st = utf8_decode(s + j, slen - j, &cp);
        if (is_word_cp(cp)) {
          j += st;
          continue;
        }
        break;
      }
      size_t tlen = j - (i + 1);
      size_t k = j;
      while (k < slen && s[k] != '>') k++;
      if (k < slen && s[k] == '>') {
        size_t body_start = k + 1;
        size_t close_pos = body_start;
        bool found_close = false;
        while (close_pos + 2 + tlen < slen) {
          if (s[close_pos] == '<' && s[close_pos + 1] == '/' &&
              memcmp(s + close_pos + 2, s + i + 1, tlen) == 0 &&
              s[close_pos + 2 + tlen] == '>') {
            found_close = true;
            break;
          }
          close_pos++;
        }
        if (found_close) {
          i = close_pos + 2 + tlen + 1;
          continue;
        }
      }
    }
    buf_putc(&step2, s[i++]);
  }
  buf_free(&step1);
  return buf_take(&step2);
}

static bool ci_eq_n(const char *a, const char *b, size_t n) {
  for (size_t i = 0; i < n; i++) {
    unsigned char ca = (unsigned char)a[i];
    unsigned char cb = (unsigned char)b[i];
    if (tolower(ca) != tolower(cb)) return false;
  }
  return true;
}

static bool prompt_opens_lock(const char *typed) {
  static const char *const words[] = {
    "setup-matt-pocock-skills",
    "writing-for-agents",
    "domain-modeling",
    "documentation",
    "glossary.md",
    "context.md",
    "documented",
    "agents.md",
    "claude.md",
    "changelog",
    "comments",
    "glossary",
    "skill.md",
    "document",
    "comment",
    "readme",
    "adrs",
    "docs",
    "adr",
    "doc"
  };
  bool leads[256] = { ['c'] = true };
  for (size_t w = 0; w < sizeof(words) / sizeof(words[0]); w++) leads[(unsigned char)words[w][0]] = true;
  size_t len = strlen(typed);
  for (size_t i = 0; i < len;) {
    bool start_ok = leads[tolower((unsigned char)typed[i])] && !prev_is_word(typed, i);
    if (start_ok) {
      if (len - i >= 7 && memcmp(typed + i, "CONTEXT", 7) == 0 && !next_is_word(typed, len, i + 7)) {
        return true;
      }
      for (size_t w = 0; w < sizeof(words) / sizeof(words[0]); w++) {
        size_t wl = strlen(words[w]);
        if (len - i >= wl && ci_eq_n(typed + i, words[w], wl) && !next_is_word(typed, len, i + wl)) {
          return true;
        }
      }
    }
    uint32_t cp = 0;
    i += utf8_decode(typed + i, len - i, &cp);
  }
  return false;
}

static void cmd_grant(void) {
  JVal *input = read_input_json();
  char *raw_prompt = j_as_text(jobj_get(input, "prompt"));
  char *typed = strip_grant_tags(raw_prompt);
  free(raw_prompt);
  bool match = prompt_opens_lock(typed);
  free(typed);
  if (!match) {
    jval_free(input);
    return;
  }
  char *session = j_as_text(jobj_get(input, "session_id"));
  jval_free(input);
  if (session[0] == '\0') {
    free(session);
    return;
  }
  mkdir_p(g_grants);
  struct timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  int64_t now_ms = (int64_t)ts.tv_sec * 1000LL + (int64_t)(ts.tv_nsec / 1000000L);
  prune_old(open(g_grants, O_RDONLY | O_DIRECTORY), now_ms);
  bool already_open = is_open(session);
  Buf path;
  buf_init(&path);
  buf_printf(&path, "%s/%s", g_grants, session);
  free(session);
  int fd = open(path.data, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd >= 0) close(fd);
  buf_free(&path);
  if (!already_open) {
    fd_printf(STDOUT_FILENO, "doc-lock: open for this session, so comment and Markdown changes are allowed.\n");
  }
}

static char *swap_edit(const char *before, const JVal *edit) {
  char *old = j_as_text(j_alt2(jobj_get(edit, "old_string"), jobj_get(edit, "oldText")));
  char *repl = j_as_text(j_alt2(jobj_get(edit, "new_string"), jobj_get(edit, "newText")));
  if (old[0] == '\0') {
    free(old);
    return repl;
  }
  const JVal *ra = jobj_get(edit, "replace_all");
  bool replace_all = (ra && ra->type == J_BOOL && ra->u.b);
  size_t olen = strlen(old);
  if (replace_all) {
    Buf b;
    buf_init(&b);
    const char *p = before;
    for (;;) {
      const char *hit = strstr(p, old);
      if (!hit) {
        buf_put(&b, p);
        break;
      }
      buf_put_n(&b, p, (size_t)(hit - p));
      buf_put(&b, repl);
      p = hit + olen;
    }
    free(old);
    free(repl);
    return buf_take(&b);
  }
  const char *hit = strstr(before, old);
  if (!hit) {
    free(old);
    free(repl);
    return xstrdup(before);
  }
  Buf b;
  buf_init(&b);
  buf_put_n(&b, before, (size_t)(hit - before));
  buf_put(&b, repl);
  buf_put(&b, hit + olen);
  free(old);
  free(repl);
  return buf_take(&b);
}

static char *proposed_content(const JVal *tool_input, const char *before) {
  const JVal *c = jobj_get(tool_input, "content");
  if (c && c->type != J_NULL) return j_as_text(c);
  const JVal *edits = jobj_get(tool_input, "edits");
  if (edits && edits->type == J_ARR) {
    char *cur = xstrdup(before);
    for (size_t i = 0; i < edits->u.arr.len; i++) {
      char *next = swap_edit(cur, edits->u.arr.items[i]);
      free(cur);
      cur = next;
    }
    return cur;
  }
  return swap_edit(before, tool_input);
}

typedef struct {
  char *op;
  char *path;
  bool base_file;
  Buf added;
  Buf removed;
  char *move;
} Entry;

typedef struct {
  Entry *items;
  size_t len;
  size_t cap;
} EntryList;

static void elist_free(EntryList *el) {
  for (size_t i = 0; i < el->len; i++) {
    free(el->items[i].op);
    free(el->items[i].path);
    buf_free(&el->items[i].added);
    buf_free(&el->items[i].removed);
    free(el->items[i].move);
  }
  free(el->items);
}

static Entry *elist_push(EntryList *el, const char *op, const char *path, bool base_file, const char *move) {
  if (el->len == el->cap) {
    el->cap = el->cap ? el->cap * 2 : 8;
    el->items = xrealloc(el->items, el->cap * sizeof(Entry));
  }
  Entry *e = &el->items[el->len++];
  e->op = xstrdup(op);
  e->path = xstrdup(path);
  e->base_file = base_file;
  buf_init(&e->added);
  buf_init(&e->removed);
  e->move = xstrdup(move);
  return e;
}

static void apply_body_line(Entry *e, const char *line, size_t len) {
  if (len > 0 && line[0] == '+') {
    buf_put_n(&e->added, line + 1, len - 1);
    buf_putc(&e->added, '\n');
  } else if (len > 0 && line[0] == '-') {
    buf_put_n(&e->removed, line + 1, len - 1);
    buf_putc(&e->removed, '\n');
  } else if (len >= 13 && memcmp(line, "*** Move to: ", 13) == 0) {
    free(e->move);
    e->move = xstrdup_n(line + 13, len - 13);
  } else if (len >= 3 && memcmp(line, "MV ", 3) == 0) {
    free(e->move);
    e->move = xstrdup_n(line + 3, len - 3);
  } else {
    size_t tl = len;
    if (tl > 0 && line[tl - 1] == ' ') tl--;
    if (tl == 3 && memcmp(line, "REM", 3) == 0) {
      free(e->op);
      e->op = xstrdup("Delete");
    }
  }
}

static bool match_patch_header(const char *line, size_t len, const char **op_out, const char **path_out, size_t *plen_out) {
  static const char *const prefs[] = { "*** Add File: ", "*** Update File: ", "*** Delete File: " };
  static const char *const ops[] = { "Add", "Update", "Delete" };
  for (size_t i = 0; i < 3; i++) {
    size_t pl = strlen(prefs[i]);
    if (len >= pl && memcmp(line, prefs[i], pl) == 0) {
      *op_out = ops[i];
      *path_out = line + pl;
      *plen_out = len - pl;
      return true;
    }
  }
  return false;
}

static bool match_hashline_header(const char *line, size_t len, const char **path_out, size_t *plen_out) {
  if (len < 8 || line[0] != '[') return false;
  size_t end = len;
  while (end > 0) {
    size_t step = 0;
    for (size_t k = 1; k <= 3 && k <= end; k++) {
      if (is_js_space_at(line + end - k, k) == k) {
        step = k;
        break;
      }
    }
    if (!step) break;
    end -= step;
  }
  if (end < 8 || line[end - 1] != ']') return false;
  if (line[end - 6] != '#') return false;
  for (size_t k = end - 5; k < end - 1; k++) {
    if (!isxdigit((unsigned char)line[k])) return false;
  }
  if (end - 6 <= 1) return false;
  *path_out = line + 1;
  *plen_out = (end - 6) - 1;
  return true;
}

static void envelope_files(const JVal *tool_input, EntryList *out) {
  memset(out, 0, sizeof(*out));
  const JVal *edits = jobj_get(tool_input, "edits");
  bool structured = false;
  if (edits && edits->type == J_ARR) {
    for (size_t i = 0; i < edits->u.arr.len; i++) {
      const JVal *e = edits->u.arr.items[i];
      if (jobj_get(e, "diff") != NULL || jobj_get(e, "op") != NULL || jobj_get(e, "rename") != NULL) {
        structured = true;
        break;
      }
    }
  }
  if (structured) {
    char *base_path = j_as_text(jobj_get(tool_input, "path"));
    for (size_t i = 0; i < edits->u.arr.len; i++) {
      const JVal *e = edits->u.arr.items[i];
      char *op_s = j_as_text(jobj_get(e, "op"));
      const char *op = strcmp(op_s, "create") == 0 ? "Add" : (strcmp(op_s, "delete") == 0 ? "Delete" : "Update");
      const JVal *ren = jobj_get(e, "rename");
      char *move = j_present(ren) ? j_as_text(ren) : xstrdup("");
      Entry *ent = elist_push(out, op, base_path, false, move);
      free(op_s);
      free(move);
      char *diff = j_as_text(jobj_get(e, "diff"));
      const char *p = diff;
      for (;;) {
        const char *nl = strchr(p, '\n');
        size_t ll = nl ? (size_t)(nl - p) : strlen(p);
        apply_body_line(ent, p, ll);
        if (!nl) break;
        p = nl + 1;
      }
      free(diff);
    }
    free(base_path);
    return;
  }

  const JVal *src_v = j_alt2(jobj_get(tool_input, "command"), jobj_get(tool_input, "input"));
  if (!src_v || src_v->type != J_STR) return;
  const char *p = src_v->u.s;
  for (;;) {
    const char *nl = strchr(p, '\n');
    size_t ll = nl ? (size_t)(nl - p) : strlen(p);
    const char *op = NULL;
    const char *hp = NULL;
    size_t hlen = 0;
    if (match_patch_header(p, ll, &op, &hp, &hlen)) {
      char *ps = xstrdup_n(hp, hlen);
      elist_push(out, op, ps, false, "");
      free(ps);
    } else if (match_hashline_header(p, ll, &hp, &hlen)) {
      char *ps = xstrdup_n(hp, hlen);
      elist_push(out, "Update", ps, true, "");
      free(ps);
    } else if (out->len > 0) {
      apply_body_line(&out->items[out->len - 1], p, ll);
    }
    if (!nl) break;
    p = nl + 1;
  }
}

static void envelope_edit(const EntryList *entries, const char *session) {
  bool found = false;
  for (size_t i = 0; i < entries->len; i++) {
    const Entry *e = &entries->items[i];
    char *path = absolute_path(e->path);
    char *target = absolute_path(e->move[0] ? e->move : e->path);
    if (is_markdown(path) || is_markdown(target)) {
      if (in_work_tree(path) || in_work_tree(target)) {
        refuse_markdown(target);
        found = true;
      }
      free(path);
      free(target);
      continue;
    }
    if (strcmp(e->op, "Delete") == 0) {
      free(path);
      free(target);
      continue;
    }
    Lang lang = language_for_path(target);
    if (lang == LANG_NONE) {
      free(path);
      free(target);
      continue;
    }
    size_t disk_len = 0;
    char *disk = on_disk(path, &disk_len);
    record_baseline(session, path, disk, disk_len);
    Buf kept_b, prop_b;
    buf_init(&kept_b);
    buf_init(&prop_b);
    if (e->base_file) {
      buf_put_n(&kept_b, disk, disk_len);
    } else {
      if (e->removed.len > 0) buf_put_n(&kept_b, e->removed.data, e->removed.len);
      buf_putc(&kept_b, '\n');
    }
    if (e->added.len > 0) buf_put_n(&prop_b, e->added.data, e->added.len);
    buf_putc(&prop_b, '\n');
    CommentList fresh;
    fresh_comments(lang, kept_b.data, kept_b.len, prop_b.data, prop_b.len, &fresh);
    buf_free(&kept_b);
    buf_free(&prop_b);
    credit_restored_comments(&fresh, lang, path, disk, disk_len, session);
    if (fresh.len > 0 && (in_work_tree(path) || in_work_tree(target))) {
      size_t tdisk_len = disk_len;
      char *tdisk = strcmp(target, path) == 0 ? disk : on_disk(target, &tdisk_len);
      credit_worktree_comments(&fresh, lang, path, target, tdisk, tdisk_len, session);
      if (tdisk != disk) free(tdisk);
      if (fresh.len > 0) {
        char *added = report_fresh(&fresh, false);
        refuse_comments(target, added);
        free(added);
        found = true;
      }
    }
    clist_free(&fresh);
    free(disk);
    free(path);
    free(target);
  }
  if (found) block_exit();
}

static void file_edit(const JVal *tool_input, const char *file_path, const char *session) {
  if (!file_path || file_path[0] == '\0') return;
  char *path = absolute_path(file_path);
  if (is_markdown(path)) {
    if (in_work_tree(path)) {
      refuse_markdown(NULL);
      free(path);
      block_exit();
    }
    free(path);
    return;
  }
  Lang lang = language_for_path(path);
  if (lang == LANG_NONE) {
    free(path);
    return;
  }
  size_t old_len = 0;
  char *old = on_disk(path, &old_len);
  record_baseline(session, path, old, old_len);
  char *prop_raw = proposed_content(tool_input, old);
  Buf prop;
  buf_init(&prop);
  buf_printf(&prop, "%s\n", prop_raw);
  free(prop_raw);
  CommentList fresh;
  fresh_comments(lang, old, old_len, prop.data, prop.len, &fresh);
  buf_free(&prop);
  credit_restored_comments(&fresh, lang, path, old, old_len, session);
  bool tracked = fresh.len > 0 && in_work_tree(path);
  if (tracked) credit_worktree_comments(&fresh, lang, path, NULL, old, old_len, session);
  free(old);
  if (fresh.len == 0 || !tracked) {
    clist_free(&fresh);
    free(path);
    return;
  }
  char *added = report_fresh(&fresh, true);
  clist_free(&fresh);
  refuse_comments(NULL, added);
  free(added);
  free(path);
  block_exit();
}

static void cmd_edit(void) {
  JVal *input = read_input_json();
  const JVal *tool_input = jobj_get(input, "tool_input");
  const char *event = jobj_str(input, "hook_event_name");
  const char *tool = jobj_str(input, "tool_name");
  g_edit = true;
  g_claude = event && strcmp(event, "PreToolUse") == 0 && tool && strcmp(tool, "apply_patch") != 0;
  buf_init(&g_deny);
  char *session = j_as_text(jobj_get(input, "session_id"));
  char *cwd = j_as_text(jobj_get(input, "cwd"));
  char *file_path = j_as_text(j_alt2(jobj_get(tool_input, "file_path"), jobj_get(tool_input, "path")));
  if (is_open(session)) {
    free(session);
    free(cwd);
    free(file_path);
    jval_free(input);
    return;
  }
  if (cwd[0] != '\0') enter_dir(cwd);
  EntryList entries;
  envelope_files(tool_input, &entries);
  if (entries.len > 0) {
    envelope_edit(&entries, session);
  } else {
    file_edit(tool_input, file_path, session);
  }
  elist_free(&entries);
  free(session);
  free(cwd);
  free(file_path);
  jval_free(input);
}

static const char *agent_session(void) {
  const char *v = getenv("CLAUDECODE");
  if (v && strcmp(v, "1") == 0) {
    const char *s = getenv("CLAUDE_CODE_SESSION_ID");
    return s ? s : "";
  }
  v = getenv("CODEX_SESSION_ID");
  if (v && v[0] != '\0') return v;
  v = getenv("PI_CODING_AGENT");
  if (v && strcmp(v, "true") == 0) {
    const char *s = getenv("PI_SESSION_ID");
    return s ? s : "";
  }
  v = getenv("AGENT");
  if (v && strcmp(v, "1") == 0) {
    const char *s = getenv("DOC_LOCK_SESSION");
    return s ? s : "";
  }
  return NULL;
}

typedef struct {
  char *path;
  bool deleted;
  char *before;
  size_t blen;
  char *after;
  size_t alen;
} DiffItem;

static bool check_diff_items(DiffItem *items, size_t count) {
  Tally pool;
  tally_init(&pool, 32);
  for (size_t i = 0; i < count; i++) {
    Lang lang = language_for_path(items[i].path);
    if (lang == LANG_NONE || is_markdown(items[i].path) || items[i].blen == 0) continue;
    Tally tb, ta;
    collect_norm_comments(lang, items[i].before, items[i].blen, &tb);
    collect_norm_comments(lang, items[i].deleted ? "" : items[i].after, items[i].deleted ? 0 : items[i].alen, &ta);
    Lang pid = comment_pool_id(lang);
    for (size_t s = 0; s < tb.cap; s++) {
      if (!tb.slots[s].used) continue;
      int *ap = tally_slot(&ta, tb.slots[s].key, false);
      int net = tb.slots[s].count - (ap ? *ap : 0);
      if (net > 0) {
        Buf pk;
        buf_init(&pk);
        buf_printf(&pk, "%d:%s", (int)pid, tb.slots[s].key);
        *tally_slot(&pool, pk.data, true) += net;
        buf_free(&pk);
      }
    }
    tally_free(&tb);
    tally_free(&ta);
  }

  bool found = false;
  for (size_t i = 0; i < count; i++) {
    if (is_markdown(items[i].path)) {
      refuse_markdown(items[i].path);
      found = true;
      continue;
    }
    if (items[i].deleted) continue;
    Lang lang = language_for_path(items[i].path);
    if (lang == LANG_NONE) continue;
    CommentList fresh;
    fresh_comments(lang, items[i].before, items[i].blen, items[i].after, items[i].alen, &fresh);
    Lang pid = comment_pool_id(lang);
    size_t keep = 0;
    for (size_t k = 0; k < fresh.len; k++) {
      char *line = norm_ws(fresh.items[k].text);
      Buf pk;
      buf_init(&pk);
      buf_printf(&pk, "%d:%s", (int)pid, line);
      free(line);
      int *ps = tally_slot(&pool, pk.data, false);
      buf_free(&pk);
      if (ps && *ps > 0) {
        (*ps)--;
        free(fresh.items[k].text);
      } else {
        fresh.items[keep++] = fresh.items[k];
      }
    }
    fresh.len = keep;
    if (fresh.len > 0) {
      char *added = report_fresh(&fresh, true);
      refuse_comments(items[i].path, added);
      free(added);
      found = true;
    }
    clist_free(&fresh);
  }
  tally_free(&pool);
  for (size_t i = 0; i < count; i++) {
    free(items[i].path);
    free(items[i].before);
    free(items[i].after);
  }
  free(items);
  return found;
}

static void push_diff_item(DiffItem **items, size_t *count, size_t *cap,
                           char *path, bool deleted, char *before, size_t blen, char *after, size_t alen) {
  if (*count == *cap) {
    *cap = *cap ? *cap * 2 : 16;
    *items = xrealloc(*items, *cap * sizeof(DiffItem));
  }
  (*items)[*count].path = path;
  (*items)[*count].deleted = deleted;
  (*items)[*count].before = before;
  (*items)[*count].blen = blen;
  (*items)[*count].after = after;
  (*items)[*count].alen = alen;
  (*count)++;
}

static void cmd_staged(void) {
  const char *session = agent_session();
  if (!session || is_open(session)) return;
  const char *argv[] = { "git", "-c", NO_FSMONITOR, "diff", "--cached", "--name-status", "--no-renames", "-z", NULL };
  size_t len = 0;
  char *out = capture_cmd(argv, &len, NULL);
  DiffItem *items = NULL;
  size_t count = 0, cap = 0;
  size_t pos = 0;
  while (pos < len) {
    size_t st_end = pos;
    while (st_end < len && out[st_end] != '\0') st_end++;
    if (st_end >= len) break;
    const char *status = out + pos;
    size_t p_start = st_end + 1;
    if (p_start >= len) break;
    size_t p_end = p_start;
    while (p_end < len && out[p_end] != '\0') p_end++;
    const char *path = out + p_start;
    pos = p_end + 1;

    Buf head_spec, idx_spec;
    buf_init(&head_spec);
    buf_init(&idx_spec);
    buf_printf(&head_spec, "HEAD:%s", path);
    buf_printf(&idx_spec, ":%s", path);
    const char *argv_b[] = { "git", "show", head_spec.data, NULL };
    const char *argv_a[] = { "git", "-c", NO_FSMONITOR, "show", idx_spec.data, NULL };
    size_t blen = 0, alen = 0;
    char *before = capture_cmd(argv_b, &blen, NULL);
    char *after = capture_cmd(argv_a, &alen, NULL);
    buf_free(&head_spec);
    buf_free(&idx_spec);
    push_diff_item(&items, &count, &cap, xstrdup(path), strcmp(status, "D") == 0, before, blen, after, alen);
  }
  free(out);
  if (!check_diff_items(items, count)) return;
  fd_printf(STDERR_FILENO,
            "Undo these doc changes: `doc-lock strip FILE...` deletes the comments each file gained since HEAD. "
            "Comments and Markdown change only in docs work. If the user made a change, keep it and ask them to commit it. %s\n",
            unlock_hint);
  exit(1);
}

static char *jj_file(const char *rev, const char *path, size_t *out_len, bool *ok_out) {
  Buf spec;
  buf_init(&spec);
  buf_put(&spec, "root-file:\"");
  for (const char *p = path; *p; p++) {
    if (*p == '\\' || *p == '"') buf_putc(&spec, '\\');
    buf_putc(&spec, *p);
  }
  buf_putc(&spec, '"');
  const char *argv[] = { "jj", "--no-pager", "file", "show", "-r", rev, spec.data, NULL };
  char *res = capture_cmd(argv, out_len, ok_out);
  buf_free(&spec);
  return res;
}

static void cmd_range(const char *from, const char *to) {
  const char *session = agent_session();
  if (!session || is_open(session)) return;
  const char *root_argv[] = { "jj", "root", NULL };
  size_t rlen = 0;
  bool rok = false;
  char *root = capture_cmd(root_argv, &rlen, &rok);
  if (!rok) {
    free(root);
    fd_printf(STDERR_FILENO, "doc-lock: jj root failed\n");
    exit(1);
  }
  while (rlen > 0 && root[rlen - 1] == '\n') root[--rlen] = '\0';
  enter_dir(root);
  free(root);

  const char *diff_argv[] = { "jj", "--no-pager", "--color=never", "diff", "--from", from, "--to", to, "--name-only", NULL };
  size_t plen = 0;
  char *paths = capture_cmd(diff_argv, &plen, NULL);
  DiffItem *items = NULL;
  size_t count = 0, cap = 0;
  const char *p = paths;
  while (*p) {
    const char *nl = strchr(p, '\n');
    size_t ll = nl ? (size_t)(nl - p) : strlen(p);
    if (ll > 0) {
      char *path = xstrdup_n(p, ll);
      size_t blen = 0, alen = 0;
      bool aok = false;
      char *after = jj_file(to, path, &alen, &aok);
      char *before = jj_file(from, path, &blen, NULL);
      push_diff_item(&items, &count, &cap, path, !aok, before, blen, after, alen);
    }
    if (!nl) break;
    p = nl + 1;
  }
  free(paths);
  bool found = check_diff_items(items, count);
  if (!found) return;
  fd_printf(STDERR_FILENO,
            "Take these doc changes out of the commits between %s and %s (jj edit REV, then delete them), and rerun. "
            "Comments and Markdown change only in docs work. If the user made a change, keep it and ask them to land it. %s\n",
            from, to, unlock_hint);
  exit(1);
}

static int cmp_comment_start_desc(const void *a, const void *b) {
  const Comment *ca = (const Comment *)a;
  const Comment *cb = (const Comment *)b;
  if (ca->start > cb->start) return -1;
  if (ca->start < cb->start) return 1;
  return 0;
}

static char *splice_cuts(const char *source, size_t slen, const CommentList *cuts, size_t *out_len) {
  char *cur = xmalloc(slen + 1);
  if (slen > 0) memcpy(cur, source, slen);
  cur[slen] = '\0';
  size_t cur_len = slen;

  for (size_t i = 0; i < cuts->len; i++) {
    size_t from = cuts->items[i].start;
    size_t to = cuts->items[i].end;
    size_t l = strlen(cuts->items[i].text);
    if (l > 0 && cuts->items[i].text[l - 1] == '\n' && to > from) to--;
    if (to > cur_len) to = cur_len;
    if (from > to) from = to;

    size_t a = from;
    while (a > 0 && (cur[a - 1] == ' ' || cur[a - 1] == '\t')) a--;
    size_t e = to;
    while (e < cur_len && (cur[e] == ' ' || cur[e] == '\t' || cur[e] == '\r')) e++;
    bool alone_before = (a == 0 || cur[a - 1] == '\n');

    size_t cut_start, cut_end;
    if (alone_before && (e == cur_len || cur[e] == '\n')) {
      cut_start = a;
      cut_end = (e + 1 < cur_len) ? (e + 1) : cur_len;
    } else if (alone_before) {
      cut_start = from;
      cut_end = e;
    } else {
      cut_start = a;
      cut_end = to;
    }
    size_t tail = cur_len - cut_end;
    memmove(cur + cut_start, cur + cut_end, tail + 1);
    cur_len -= (cut_end - cut_start);
  }
  *out_len = cur_len;
  return cur;
}

static void cmd_strip(int count, char **paths) {
  for (int i = 0; i < count; i++) {
    const char *path = paths[i];
    Lang lang = language_for_path(path);
    if (lang == LANG_NONE) continue;
    char *dir = path_dirname(path);
    const char *base = path_basename(path);
    Buf spec;
    buf_init(&spec);
    buf_printf(&spec, "HEAD:./%s", base);
    const char *argv[] = { "git", "-C", dir, "show", spec.data, NULL };
    size_t hlen = 0;
    char *head = capture_cmd(argv, &hlen, NULL);
    buf_free(&spec);
    free(dir);

    size_t slen = 0;
    char *source = read_file_all(path, &slen);
    if (!source) {
      free(head);
      continue;
    }
    CommentList fresh;
    fresh_comments(lang, head, hlen, source, slen, &fresh);
    free(head);
    if (fresh.len == 0) {
      clist_free(&fresh);
      free(source);
      continue;
    }
    qsort(fresh.items, fresh.len, sizeof(Comment), cmp_comment_start_desc);
    size_t wlen = 0;
    char *updated = splice_cuts(source, slen, &fresh, &wlen);
    free(source);
    if (!write_file(path, updated, wlen)) {
      fd_printf(STDERR_FILENO, "doc-lock: write %s: %s\n", path, strerror(errno));
      free(updated);
      clist_free(&fresh);
      exit(1);
    }
    free(updated);
    fd_printf(STDOUT_FILENO, "doc-lock: stripped %zu comment(s) from %s\n", fresh.len, path);
    clist_free(&fresh);
  }
}

static void cmd_parse(int count, char **paths) {
  Buf out;
  buf_init(&out);
  for (int i = 0; i < count; i++) {
    const char *path = paths[i];
    if (!is_file(path)) continue;
    Lang lang = language_for_path(path);
    if (lang == LANG_NONE) continue;
    size_t slen = 0;
    char *source = read_file_all(path, &slen);
    if (!source) continue;
    CommentList raw, code;
    scan_comments(lang, source, slen, &raw);
    filter_code_comments(&raw, &code);
    clist_free(&raw);
    free(source);

    buf_put(&out, "{\"path\":");
    jwrite_str(&out, path);
    buf_put(&out, ",\"comments\":[");
    for (size_t k = 0; k < code.len; k++) {
      const Comment *c = &code.items[k];
      if (k > 0) buf_putc(&out, ',');
      buf_put(&out, "{\"text\":");
      jwrite_str(&out, c->text);
      buf_printf(&out,
                 ",\"range\":{\"byteOffset\":{\"start\":%zu,\"end\":%zu},"
                 "\"start\":{\"line\":%u,\"column\":%u},"
                 "\"end\":{\"line\":%u,\"column\":%u}}}",
                 c->start, c->end, c->start_line, c->start_col, c->end_line, c->end_col);
    }
    buf_put(&out, "]}\n");
    clist_free(&code);
  }
  write_all(STDOUT_FILENO, out.data, out.len);
  buf_free(&out);
}

typedef struct {
  char **items;
  size_t len;
  size_t cap;
} TextList;

static void text_push(TextList *l, char *s) {
  if (l->len == l->cap) {
    l->cap = l->cap ? l->cap * 2 : 16;
    l->items = xrealloc(l->items, l->cap * sizeof(char *));
  }
  l->items[l->len++] = s;
}

static void text_free(TextList *l) {
  for (size_t i = 0; i < l->len; i++) free(l->items[i]);
  free(l->items);
  memset(l, 0, sizeof(*l));
}

static bool text_has(const TextList *l, const char *s) {
  for (size_t i = 0; i < l->len; i++) {
    if (strcmp(l->items[i], s) == 0) return true;
  }
  return false;
}

static int cmp_text(const void *a, const void *b) {
  return strcmp(*(char *const *)a, *(char *const *)b);
}

typedef struct {
  const char *s;
  size_t len;
} Span;

static size_t space_at(Span t, size_t i) {
  if (i >= t.len) return 0;
  uint32_t cp = 0;
  size_t n = utf8_decode(t.s + i, t.len - i, &cp);
  bool space = (cp >= 0x09u && cp <= 0x0Du) || cp == 0x20u || cp == 0x85u || cp == 0xA0u || cp == 0x1680u ||
               (cp >= 0x2000u && cp <= 0x200Au) || cp == 0x2028u || cp == 0x2029u || cp == 0x202Fu ||
               cp == 0x205Fu || cp == 0x3000u;
  return space ? n : 0;
}

static size_t skip_spaces(Span t, size_t i) {
  for (size_t n = space_at(t, i); n > 0; n = space_at(t, i)) i += n;
  return i;
}

static size_t skip_ink(Span t, size_t i) {
  uint32_t cp = 0;
  while (i < t.len && space_at(t, i) == 0) i += utf8_decode(t.s + i, t.len - i, &cp);
  return i;
}

static Span trim_span(Span t) {
  size_t from = skip_spaces(t, 0);
  size_t to = from;
  for (size_t i = from; i < t.len; i = skip_spaces(t, i)) {
    i = skip_ink(t, i);
    to = i;
  }
  return (Span){ t.s + from, to - from };
}

static size_t column_offset(Span line, uint32_t column) {
  size_t i = 0;
  uint32_t cp = 0;
  while (column-- > 0 && i < line.len) i += utf8_decode(line.s + i, line.len - i, &cp);
  return i;
}

static size_t comment_marker(Span t, size_t i) {
  if (i >= t.len) return 0;
  if (t.s[i] == '#') return 1;
  size_t slash = t.s[i] == '/' ? 1 : 0;
  if (slash && i + 1 < t.len && t.s[i + 1] == '/') return 2;
  size_t stars = 0;
  while (i + slash + stars < t.len && t.s[i + slash + stars] == '*') stars++;
  if (stars == 0) return 0;
  if (slash) return 1 + stars;
  return i + stars < t.len && t.s[i + stars] == '/' ? stars + 1 : 1;
}

static char *comment_prose(const char *text) {
  Span t = { text, strlen(text) };
  Buf bare;
  buf_init(&bare);
  for (size_t i = 0; i < t.len;) {
    if (i == 0 || t.s[i] == '\n') {
      size_t head = skip_spaces(t, i);
      size_t mark = comment_marker(t, head);
      if (mark > 0) {
        buf_putc(&bare, ' ');
        i = head + mark;
        i += space_at(t, i);
        continue;
      }
    }
    buf_putc(&bare, t.s[i++]);
  }
  Span b = { bare.data ? bare.data : "", bare.len };
  Buf out;
  buf_init(&out);
  for (size_t i = skip_spaces(b, 0); i < b.len; i = skip_spaces(b, i)) {
    size_t end = skip_ink(b, i);
    if (out.len > 0) buf_putc(&out, ' ');
    buf_put_n(&out, b.s + i, end - i);
    i = end;
  }
  buf_free(&bare);
  return buf_take(&out);
}

static bool is_upper_ascii(char c) { return c >= 'A' && c <= 'Z'; }
static bool is_lower_ascii(char c) { return c >= 'a' && c <= 'z'; }
static bool is_digit_ascii(char c) { return c >= '0' && c <= '9'; }

static bool starts_word(Span t, size_t i) {
  if (!is_upper_ascii(t.s[i])) return false;
  char prev = t.s[i - 1];
  return is_lower_ascii(prev) || (is_upper_ascii(prev) && i + 1 < t.len && is_lower_ascii(t.s[i + 1]));
}

static bool next_word(Span t, size_t *at, Span *word) {
  while (*at < t.len) {
    size_t from = *at, end = from;
    while (end < t.len && (is_upper_ascii(t.s[end]) || is_lower_ascii(t.s[end])) &&
           !(end > from && starts_word(t, end))) end++;
    *at = end > from ? end : from + 1;
    *word = (Span){ t.s + from, end - from };
    if (word->len >= 3) return true;
  }
  return false;
}

static size_t stem_len(Span word) {
  char last = word.s[word.len - 1];
  return word.len >= 4 && (last == 's' || last == 'S') ? word.len - 1 : word.len;
}

static bool mentions_stem(Span t, const char *stem) {
  size_t len = strlen(stem), at = 0;
  for (Span word; next_word(t, &at, &word);) {
    if (stem_len(word) == len && ascii_ieq_n(word.s, stem, len)) return true;
  }
  return false;
}

static void push_stem(TextList *words, Span word) {
  static const char *const stopwords[] = {
    "the", "and", "for", "with", "from", "that", "this", "not", "are", "was", "were", "have", "has", "had",
    "into", "only", "when", "all", "use", "uses", "used", "via", "per", "let", "rec", "true", "false", "null",
    "pkgs", "lib", "config", "options", "types", "mkif", "mkoption", "mkforce", "mkdefault", "mkmerge",
    "inherit", "import",
  };
  char *stem = xstrdup_n(word.s, stem_len(word));
  for (char *p = stem; *p; p++) *p = (char)tolower((unsigned char)*p);
  bool skip = text_has(words, stem);
  for (size_t i = 0; !skip && i < sizeof(stopwords) / sizeof(stopwords[0]); i++) skip = strcmp(stem, stopwords[i]) == 0;
  if (skip) {
    free(stem);
  } else {
    text_push(words, stem);
  }
}

static TextList word_stems(Span t) {
  TextList words = { 0 };
  size_t at = 0;
  for (Span word; next_word(t, &at, &word);) push_stem(&words, word);
  if (words.len > 1) qsort(words.items, words.len, sizeof(char *), cmp_text);
  return words;
}

static size_t binding_name_len(Span code, bool quotes, char mark) {
  size_t i = 0;
  while (i < code.len && (is_upper_ascii(code.s[i]) || is_lower_ascii(code.s[i]) || is_digit_ascii(code.s[i]) ||
                          memchr("_.-", code.s[i], 3) || (quotes && code.s[i] == '"'))) i++;
  size_t after = skip_spaces(code, i);
  return after < code.len && code.s[after] == mark ? i : 0;
}

static TextList binding_stems(Span line) {
  const char *hash = line.len > 0 ? memchr(line.s, '#', line.len) : NULL;
  if (hash) line.len = (size_t)(hash - line.s);
  Span code = trim_span(line);
  size_t len = binding_name_len(code, true, '=');
  if (len == 0) len = binding_name_len(code, false, ':');
  return word_stems((Span){ code.s, len });
}

static bool has_date_stamp(const char *s) {
  size_t len = strlen(s);
  for (size_t i = 0; i + 7 <= len; i++) {
    const char *p = s + i;
    if (p[0] == '2' && p[1] == '0' && is_digit_ascii(p[2]) && is_digit_ascii(p[3]) && p[4] == '-' &&
        (p[5] == '0' || p[5] == '1') && is_digit_ascii(p[6]) && !prev_is_word(s, i) && !next_is_word(s, len, i + 7)) {
      return true;
    }
  }
  return false;
}

static bool has_history_words(const char *s) {
  static const char *const phrases[] = {
    "retired", "used to", "no longer", "re-enabled", "previously", "formerly", "(was",
  };
  size_t len = strlen(s);
  for (size_t i = 0; i < len; i++) {
    char lead = (char)tolower((unsigned char)s[i]);
    for (size_t k = 0; k < sizeof(phrases) / sizeof(phrases[0]); k++) {
      if (phrases[k][0] != lead) continue;
      size_t n = strlen(phrases[k]);
      if (i + n > len || !ascii_ieq_n(s + i, phrases[k], n) || next_is_word(s, len, i + n)) continue;
      if (phrases[k][0] == '(' || !prev_is_word(s, i)) return true;
    }
  }
  return false;
}

typedef struct {
  uint32_t start;
  uint32_t end;
  size_t tail;
  bool inline_code;
  Buf text;
} CommentBlock;

static Span line_around(Span src, size_t pos) {
  size_t from = pos;
  while (from > 0 && src.s[from - 1] != '\n') from--;
  const char *nl = memchr(src.s + pos, '\n', src.len - pos);
  size_t end = nl ? (size_t)(nl - src.s) : src.len;
  return (Span){ src.s + from, end - from };
}

static Span line_after(Span src, size_t pos) {
  const char *nl = memchr(src.s + pos, '\n', src.len - pos);
  return nl ? line_around(src, (size_t)(nl - src.s) + 1) : (Span){ "", 0 };
}

static void add_reason(Buf *reasons, const char *sep, const char *reason) {
  if (reasons->len > 0) buf_put(reasons, sep);
  buf_put(reasons, reason);
}

static void judge_block(const char *path, Span src, const CommentBlock *b, TextList *hard, TextList *candidates) {
  Span next = trim_span(line_after(src, b->tail));
  char *prose = comment_prose(b->text.data);
  uint32_t count = b->end - b->start + 1;
  Buf fails, hints;
  buf_init(&fails);
  buf_init(&hints);
  if (count > 3) buf_printf(&fails, "over 3 lines (%u)", count);
  if (has_date_stamp(b->text.data)) add_reason(&fails, ", ", "date stamp");
  size_t closers = 0;
  while (closers < next.len && memchr("})];", next.s[closers], 4)) closers++;
  if (!b->inline_code && closers == next.len) add_reason(&fails, ", ", "orphan comment");
  if (has_history_words(b->text.data)) add_reason(&hints, "; ", "history words");
  if (!b->inline_code) {
    TextList named = binding_stems(next);
    Buf shared;
    buf_init(&shared);
    for (size_t i = 0; i < named.len; i++) {
      if (mentions_stem((Span){ prose, strlen(prose) }, named.items[i])) add_reason(&shared, ", ", named.items[i]);
    }
    if (shared.len > 0) {
      add_reason(&hints, "; ", "shares words with next line (");
      buf_printf(&hints, "%s)", shared.data);
    }
    buf_free(&shared);
    text_free(&named);
  }
  if (fails.len > 0) {
    Buf row;
    buf_init(&row);
    buf_printf(&row, "%s:%u-%u\t%s\t%s", path, b->start + 1, b->end + 1, fails.data, prose);
    text_push(hard, buf_take(&row));
  }
  if (hints.len > 0) {
    Buf row;
    buf_init(&row);
    buf_printf(&row, "%s:%u-%u\t%s\tcode: %.*s\tcomment: %s", path, b->start + 1, b->end + 1, hints.data,
               (int)next.len, next.s, prose);
    text_push(candidates, buf_take(&row));
  }
  buf_free(&fails);
  buf_free(&hints);
  free(prose);
}

static void lint_file(const char *path, const char *shown, Buf *file, TextList *hard, TextList *candidates) {
  Lang lang = language_for_path(path);
  if (lang == LANG_NONE || !read_regular(path, file)) return;
  Span src = { file->data, file->len };
  CommentList raw, code;
  scan_comments(lang, src.s, src.len, &raw);
  filter_code_comments(&raw, &code);
  clist_free(&raw);
  CommentBlock block = { 0 };
  bool open = false;
  for (size_t i = 0; i < code.len; i++) {
    const Comment *c = &code.items[i];
    Span first = line_around(src, c->start);
    Span last = line_around(src, c->end);
    size_t before = column_offset(first, c->start_col);
    size_t after = column_offset(last, c->end_col);
    bool inline_code = trim_span((Span){ first.s, before }).len > 0 ||
                       trim_span((Span){ last.s + after, last.len - after }).len > 0;
    if (open && !block.inline_code && !inline_code && c->start_line == block.end + 1) {
      block.end = c->end_line;
      block.tail = c->end;
      buf_putc(&block.text, '\n');
      buf_put(&block.text, c->text);
      continue;
    }
    if (open) judge_block(shown, src, &block, hard, candidates);
    buf_free(&block.text);
    block.start = c->start_line;
    block.end = c->end_line;
    block.tail = c->end;
    block.inline_code = inline_code;
    buf_put(&block.text, c->text);
    open = true;
  }
  if (open) judge_block(shown, src, &block, hard, candidates);
  buf_free(&block.text);
  clist_free(&code);
}

static void find_nix_files(const char *dir, TextList *out) {
  static const char *const pruned[] = { ".", "..", ".git", ".jj", "node_modules", "references", ".claude" };
  DIR *d = opendir(dir);
  if (!d) return;
  for (struct dirent *e = readdir(d); e; e = readdir(d)) {
    bool skip = strncmp(e->d_name, "result", 6) == 0;
    for (size_t i = 0; !skip && i < sizeof(pruned) / sizeof(pruned[0]); i++) skip = strcmp(e->d_name, pruned[i]) == 0;
    if (skip) continue;
    unsigned char type = entry_type(d, e);
    if (type != DT_DIR && !(type == DT_REG && ends_with(e->d_name, ".nix"))) continue;
    Buf path;
    buf_init(&path);
    if (strcmp(dir, ".") != 0) buf_printf(&path, "%s/", dir);
    buf_put(&path, e->d_name);
    if (type == DT_DIR) {
      find_nix_files(path.data, out);
      buf_free(&path);
    } else {
      text_push(out, buf_take(&path));
    }
  }
  closedir(d);
}

static void put_section(Buf *out, const char *title, const TextList *rows) {
  buf_put(out, title);
  for (size_t i = 0; i < rows->len; i++) buf_printf(out, "  %s\n", rows->items[i]);
  if (rows->len == 0) buf_put(out, "  none\n");
}

enum { LINT_BATCH = 8, LINT_THREADS = 8, LINT_FILES_PER_THREAD = 32 };

typedef struct {
  TextList hard;
  TextList candidates;
} LintRows;

typedef struct {
  const TextList *files;
  const char *cwd;
  size_t cwd_len;
  LintRows *rows;
  _Atomic size_t next;
} LintJob;

static void *lint_batches(void *arg) {
  LintJob *job = arg;
  const TextList *files = job->files;
  Buf file;
  buf_init(&file);
  for (size_t at; (at = atomic_fetch_add(&job->next, LINT_BATCH)) < files->len;) {
    for (size_t i = at; i < files->len && i < at + LINT_BATCH; i++) {
      const char *path = files->items[i];
      bool below = job->cwd_len > 0 && strncmp(path, job->cwd, job->cwd_len) == 0 && path[job->cwd_len] == '/';
      lint_file(path, below ? path + job->cwd_len + 1 : path, &file, &job->rows[i].hard, &job->rows[i].candidates);
    }
  }
  buf_free(&file);
  return NULL;
}

static void lint_all(LintJob *job) {
  size_t threads = job->files->len / LINT_FILES_PER_THREAD;
  if (threads > LINT_THREADS) threads = LINT_THREADS;
  pthread_t helpers[LINT_THREADS];
  size_t started = 0;
  while (started + 1 < threads && pthread_create(&helpers[started], NULL, lint_batches, job) == 0) started++;
  lint_batches(job);
  while (started > 0) pthread_join(helpers[--started], NULL);
}

static void text_move(TextList *to, TextList *from) {
  for (size_t i = 0; i < from->len; i++) text_push(to, from->items[i]);
  free(from->items);
}

static int cmd_lint(int count, char **args) {
  bool only_candidates = count > 0 && strcmp(args[0], "--candidates") == 0;
  TextList files = { 0 };
  for (int i = only_candidates ? 1 : 0; i < count; i++) text_push(&files, xstrdup(args[i]));
  if (files.len == 0) {
    find_nix_files(".", &files);
    if (files.len > 1) qsort(files.items, files.len, sizeof(char *), cmp_text);
  }
  char cwd[PATH_MAX];
  size_t cwd_len = getcwd(cwd, sizeof(cwd)) ? strlen(cwd) : 0;
  size_t slots = files.len * sizeof(LintRows);
  LintJob job = { .files = &files, .cwd = cwd, .cwd_len = cwd_len, .rows = memset(xmalloc(slots), 0, slots) };
  lint_all(&job);
  TextList hard = { 0 };
  TextList candidates = { 0 };
  for (size_t i = 0; i < files.len; i++) {
    text_move(&hard, &job.rows[i].hard);
    text_move(&candidates, &job.rows[i].candidates);
  }
  free(job.rows);
  int rc = 0;
  Buf out;
  buf_init(&out);
  if (only_candidates) {
    for (size_t i = 0; i < candidates.len; i++) buf_printf(&out, "%s\n", candidates.items[i]);
  } else {
    put_section(&out, "Hard fail:\n", &hard);
    put_section(&out, "Candidate list:\n", &candidates);
    rc = hard.len > 0 ? 1 : 0;
  }
  write_all(STDOUT_FILENO, out.data, out.len);
  buf_free(&out);
  text_free(&files);
  text_free(&hard);
  text_free(&candidates);
  return rc;
}

static void usage(const char *msg) {
  fd_printf(STDERR_FILENO, "%s\n", msg);
  exit(64);
}

int main(int argc, char **argv) {
  const char *mode = argc >= 2 ? argv[1] : "";
  if (strcmp(mode, "lint") == 0) return cmd_lint(argc - 2, argv + 2);
  if (env_nonempty("DOC_LOCK_OFF") && strcmp(mode, "parse") != 0) return 0;
  if ((strcmp(mode, "grant") == 0 || strcmp(mode, "edit") == 0) && isatty(STDIN_FILENO)) {
    fd_printf(STDERR_FILENO, "doc-lock %s is a hook that reads JSON on standard input. Ask for docs work in chat to open the lock.\n", mode);
    return 64;
  }
  init_globals();
  init_path();
  if (strcmp(mode, "grant") == 0) {
    cmd_grant();
  } else if (strcmp(mode, "edit") == 0) {
    cmd_edit();
  } else if (strcmp(mode, "staged") == 0) {
    cmd_staged();
  } else if (strcmp(mode, "range") == 0) {
    if (argc != 4) usage("usage: doc-lock range FROM TO");
    cmd_range(argv[2], argv[3]);
  } else if (strcmp(mode, "parse") == 0) {
    cmd_parse(argc - 2, argv + 2);
  } else if (strcmp(mode, "strip") == 0) {
    cmd_strip(argc - 2, argv + 2);
  } else {
    usage("usage: doc-lock grant|edit|staged|range FROM TO|strip|parse FILE...|lint [--candidates] [FILE...]");
  }
  return 0;
}
