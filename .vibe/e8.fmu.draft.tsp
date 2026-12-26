import "@ebusd/ebus-typespec";
import "./_templates.tsp";
using Ebus;
using Ebus.Num;
using Ebus.Dtm;
using Ebus.Str;
namespace Vaillant;

// @zz(0xe8)
namespace Fmu {
  // ,FMU00,FMU,0010011923
  //
  // EBAUCHE non testée, générée à partir d'une capture réelle du 2025-12-10
  // (PAC Saunier Duval, HMU01 SW 0305 / HW 8802 maître 0x03, FMU00 SW 0203 / HW 6502 esclave 0xe8).
  // Le FMU00 est l'unité extérieure de la PAC (cf. issue john30/ebusd-configuration#203,
  // ouverte depuis 2020, label "help wanted", aucune PR à ce jour).
  //
  // Seuls messages observés : lectures du maître HMU (0x03) :
  //   03 e8 b5 12 06 0b <id1_lo> <id1_hi> <id2_lo> <id2_hi> 00
  // réponse :
  //   0b <val_lo> <val_hi> 00 00 01 ff ff ff ff ff 00
  //
  // La sémantique est inconnue. Observations brutes (id1/id2 en LE, valeur en LE) :
  //   0217/0206 -> 0x01c9 = 457
  //   012c/0123 -> 0x012d = 301   (demande répétée 8x, valeur stable)
  //   0238/0226 -> 0x01ea = 490
  //   014d/0143 -> 0x012e = 302
  //   025a/0247 -> 0x020f = 527
  //   015e/0153 -> 0x0141 = 321
  //   016e/0163 -> 0x0138 = 312
  //   027a/0266 -> 0x022f = 559
  //   0190/0184 -> 0x0147 = 327
  //   0293/027f -> 0x015c = 348
  //   029b/0286 -> 0x024b = 587
  //   02a3/028e -> 0x026c = 620
  //   01b2/01a4 -> 0x0167 = 359
  //   01d4/01c5 -> 0x018c = 396
  //   01f5/01e5 -> 0x01ab = 427
  // Hypothèse non vérifiée : valeur en minutes de la journée (5:01 à 10:20),
  // cohérent avec une capture matinale ; les 5 x 0xFF et le 0x01 restent non décodés.
  //
  // À compléter par la méthode john30 : ebusctl grab + decode, cf. wiki ebusd.

  /** structure de réponse observée (à confirmer) */
  model FmuValue {
    /** valeur 16 bits LE, signification inconnue */
    value: UIN;

    /** 9 octets non décodés : 00 00 01 ff ff ff ff ff 00 */
    @maxLength(9)
    ign: IGN;
  }

  @inherit(FmuValue)
  @base(MF, 0x12, 0x6, 0xb, 0x17, 0x02, 0x06, 0x02, 0x00)
  model Value0217 {}

  @inherit(FmuValue)
  @base(MF, 0x12, 0x6, 0xb, 0x2c, 0x01, 0x23, 0x01, 0x00)
  model Value012c {}

  @inherit(FmuValue)
  @base(MF, 0x12, 0x6, 0xb, 0x38, 0x02, 0x26, 0x02, 0x00)
  model Value0238 {}

  @inherit(FmuValue)
  @base(MF, 0x12, 0x6, 0xb, 0x4d, 0x01, 0x43, 0x01, 0x00)
  model Value014d {}

  @inherit(FmuValue)
  @base(MF, 0x12, 0x6, 0xb, 0x5a, 0x02, 0x47, 0x02, 0x00)
  model Value025a {}

  @inherit(FmuValue)
  @base(MF, 0x12, 0x6, 0xb, 0x5e, 0x01, 0x53, 0x01, 0x00)
  model Value015e {}

  @inherit(FmuValue)
  @base(MF, 0x12, 0x6, 0xb, 0x6e, 0x01, 0x63, 0x01, 0x00)
  model Value016e {}

  @inherit(FmuValue)
  @base(MF, 0x12, 0x6, 0xb, 0x7a, 0x02, 0x66, 0x02, 0x00)
  model Value027a {}

  @inherit(FmuValue)
  @base(MF, 0x12, 0x6, 0xb, 0x90, 0x01, 0x84, 0x01, 0x00)
  model Value0190 {}

  @inherit(FmuValue)
  @base(MF, 0x12, 0x6, 0xb, 0x93, 0x02, 0x7f, 0x02, 0x00)
  model Value0293 {}

  @inherit(FmuValue)
  @base(MF, 0x12, 0x6, 0xb, 0x9b, 0x02, 0x86, 0x02, 0x00)
  model Value029b {}

  @inherit(FmuValue)
  @base(MF, 0x12, 0x6, 0xb, 0xa3, 0x02, 0x8e, 0x02, 0x00)
  model Value02a3 {}

  @inherit(FmuValue)
  @base(MF, 0x12, 0x6, 0xb, 0xb2, 0x01, 0xa4, 0x01, 0x00)
  model Value01b2 {}

  @inherit(FmuValue)
  @base(MF, 0x12, 0x6, 0xb, 0xd4, 0x01, 0xc5, 0x01, 0x00)
  model Value01d4 {}

  @inherit(FmuValue)
  @base(MF, 0x12, 0x6, 0xb, 0xf5, 0x01, 0xe5, 0x01, 0x00)
  model Value01f5 {}
}
