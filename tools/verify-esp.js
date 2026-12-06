// READ-ONLY independent check of the built PortalSpheres.esp with xEdit's parser (not Mutagen).
// Usage: node verify-esp.js <sandbox game dir containing Data/Skyrim.esm + Data/PortalSpheres.esp>
// Exit: 0 = all expectations met, 1 = mismatch, 2 = load error.
const path = require('path');
const xelib = require(process.env.XEDITLIB || 'C:/Games/steamapps/common/Skyrim Special Edition/node_modules/xeditlib');
const B = String.fromCharCode(92);
const P = (...a) => a.join(B);
const gv = (h, p) => { try { return xelib.getValue(h, p); } catch { return '<missing>'; } };

// [localFormID, signature, { element path: expected value (substring match) }]
const D = P('Magic Effect Data', 'DATA');
const EXPECT = [
  [0x800, 'SPEL', { EDID: 'PS_BluePortal', FULL: 'Blue Portal', [P('SPIT', 'Charge Time')]: '0.050000',
    [P('SPIT', 'Cast Type')]: 'Fire and Forget', [P('SPIT', 'Target Type')]: 'Aimed', [P('SPIT', 'Base Cost')]: '30',
    [P('SPIT', 'Half-cost Perk')]: 'ConjurationNovice00', [P('Effects', '[0]', 'EFID')]: 'PS_BluePortalEffect' }],
  [0x801, 'SPEL', { EDID: 'PS_OrangePortal', FULL: 'Orange Portal', [P('SPIT', 'Charge Time')]: '0.050000',
    [P('Effects', '[0]', 'EFID')]: 'PS_OrangePortalEffect' }],
  [0x802, 'MGEF', { EDID: 'PS_BluePortalEffect', [P(D, 'Archtype')]: 'Script', [P(D, 'Magic Skill')]: 'Conjuration',
    [P(D, 'Casting Type')]: 'Fire and Forget', [P(D, 'Delivery')]: 'Aimed', [P(D, 'Minimum Skill Level')]: '0',
    [P(D, 'Projectile')]: 'PS_BluePortalProjectile', [P(D, 'Explosion')]: 'NULL' }],
  [0x803, 'MGEF', { EDID: 'PS_OrangePortalEffect', [P(D, 'Archtype')]: 'Script',
    [P(D, 'Projectile')]: 'PS_OrangePortalProjectile' }],
  [0x804, 'PROJ', { EDID: 'PS_BluePortalProjectile', [P('DATA', 'Type')]: 'Missile', [P('DATA', 'Gravity')]: '0.000000',
    [P('DATA', 'Speed')]: '5000.000000', [P('DATA', 'Range')]: '4200.000000', [P('DATA', 'Explosion')]: 'NULL',
    [P('DATA', 'Light')]: 'MagicLightSummon01' }],
  [0x805, 'PROJ', { EDID: 'PS_OrangePortalProjectile', [P('DATA', 'Gravity')]: '0.000000',
    [P('DATA', 'Range')]: '4200.000000' }],
  [0x806, 'ACTI', { EDID: 'PS_PortalSphereBlue', [P('Model', 'MODL')]: 'PortalSpheres' + B + 'PortalSphereBlue.nif', FULL: '<missing>' }],
  [0x807, 'ACTI', { EDID: 'PS_PortalSphereOrange', [P('Model', 'MODL')]: 'PortalSpheres' + B + 'PortalSphereOrange.nif', FULL: '<missing>' }],
  // Long Fall Boots: ARMO -> ENCH (constant) -> MGEF (Perk to Apply) -> PERK (Mod Falling Damage x0.01 = 99 %).
  // Same shape as vanilla dunHunterQstEnchAmulet / dunHunterQSTAmuletEffect, entry point as vanilla Cushioned.
  [0x808, 'PERK', { EDID: 'PS_LongFallBootsPerk', FULL: 'Long Fall Boots',
    [P('Effects', '[0]', 'DATA', 'Entry Point', 'Entry Point')]: 'Mod Falling Damage',
    [P('Effects', '[0]', 'DATA', 'Entry Point', 'Function')]: 'Multiply Value',
    [P('Effects', '[0]', 'Function Parameters', 'EPFD', 'Float')]: '0.01' }],
  [0x809, 'MGEF', { EDID: 'PS_LongFallBootsEffect', [P(D, 'Archtype')]: 'Script', [P(D, 'Casting Type')]: 'Constant Effect',
    [P(D, 'Delivery')]: 'Self', [P(D, 'Perk to Apply')]: 'PS_LongFallBootsPerk', DNAM: '<mag>%' }],
  [0x80A, 'ENCH', { EDID: 'PS_LongFallBootsEnchantment', [P('ENIT', 'Cast Type')]: 'Constant Effect', [P('ENIT', 'Target Type')]: 'Self',
    [P('ENIT', 'Enchant Type')]: 'Enchantment', [P('Effects', '[0]', 'EFID')]: 'PS_LongFallBootsEffect',
    [P('Effects', '[0]', 'EFIT', 'Magnitude')]: '99.0' }],
  [0x80B, 'ARMO', { EDID: 'PS_LongFallBoots', FULL: 'Long Fall Boots', EITM: 'PS_LongFallBootsEnchantment',
    [P('Male world model', 'MOD2')]: 'DwarvenBootsGO.nif', [P('Armature', '[0]')]: '03F7FC',
    [P('BOD2', 'Armor Type')]: 'Heavy Armor', [P('KWDA', '[0]')]: 'ArmorHeavy', [P('KWDA', '[1]')]: 'ArmorMaterialDwarven',
    [P('KWDA', '[2]')]: 'ArmorBoots', [P('KWDA', '[3]')]: 'VendorItemArmor', [P('KWDA', '[4]')]: 'MagicDisallowEnchanting',
    [P('DATA', 'Value')]: '85', [P('DATA', 'Weight')]: '10.0', DNAM: '13' }],

  // Spot powers (0x810-0x844). Script-archetype effects with no script: the DLL reacts to the cast
  // or the effect landing. Lesser powers use the Voice equip slot like vanilla race powers.
  [0x810, 'SPEL', { EDID: 'PS_PortalFocus', [P('SPIT', 'Type')]: 'Lesser Power', ETYP: '025BEE', [P('Effects', '[0]', 'EFID')]: 'PS_PortalFocusEffect' }],
  [0x811, 'MGEF', { EDID: 'PS_PortalFocusEffect', [P(D, 'Magic Skill')]: 'Conjuration', [P(D, 'Archtype')]: 'Script', [P(D, 'Delivery')]: 'Self', [P(D, 'Casting Type')]: 'Fire and Forget' }],
  [0x813, 'SPEL', { EDID: 'PS_ReachThrough', [P('SPIT', 'Type')]: 'Spell', [P('SPIT', 'Base Cost')]: '60', [P('SPIT', 'Half-cost Perk')]: 'ConjurationApprentice25' }],
  [0x814, 'MGEF', { EDID: 'PS_ReachThroughEffect', [P(D, 'Magic Skill')]: 'Conjuration', [P(D, 'Minimum Skill Level')]: '25', [P(D, 'Delivery')]: 'Self' }],
  [0x816, 'SPEL', { EDID: 'PS_LongReach', [P('SPIT', 'Base Cost')]: '40', [P('Effects', '[0]', 'EFID')]: 'PS_LongReachEffect' }],
  [0x819, 'SPEL', { EDID: 'PS_PocketDimension', FULL: 'Portal Cache', [P('SPIT', 'Type')]: 'Lesser Power' }],
  [0x81C, 'SPEL', { EDID: 'PS_DisarmPortal', [P('SPIT', 'Target Type')]: 'Target Actor', [P('SPIT', 'Half-cost Perk')]: 'ConjurationAdept50',
    [P('Effects', '[0]', 'EFIT', 'Magnitude')]: '40' }],
  [0x81D, 'MGEF', { EDID: 'PS_DisarmPortalEffect', [P(D, 'Archtype')]: 'Disarm', [P(D, 'Delivery')]: 'Target Actor', [P(D, 'Flags', 'Hostile')]: '1',
    [P(D, 'Flags', 'Power Affects Magnitude')]: '1',  // dual cast raises the level cap (x2.2), 2026-11-19
    [P(D, 'Projectile')]: 'PS_DisarmPortalProjectile', [P('Conditions', '[0]', 'CTDA', 'Function')]: 'HasKeyword' }],
  // Hollow Body (2026-10-16): magnitude = pass-through chance (dual cast x2.2 via Power Affects Magnitude);
  // skill usage 0 because the plugin gives experience per pass-through instead of per cast.
  [0x81F, 'SPEL', { EDID: 'PS_HollowBody', [P('Effects', '[0]', 'EFIT', 'Duration')]: '60', [P('Effects', '[0]', 'EFIT', 'Magnitude')]: '50.0',
    [P('SPIT', 'Half-cost Perk')]: 'ConjurationExpert75' }],
  [0x820, 'MGEF', { EDID: 'PS_HollowBodyEffect', [P(D, 'Archtype')]: 'Script', [P(D, 'Minimum Skill Level')]: '75',
    [P(D, 'Skill Usage Multiplier')]: '0.000000',
    // Spot skin (2026-11-29): the spots play while the effect lasts, as Oakflesh's shader does; No Hit Effect would block it
    [P(D, 'Hit Shader')]: 'PS_HollowBodySpotsFXS', [P(D, 'Flags', 'No Hit Effect')]: '<missing>',
    [P(D, 'Flags', 'FX Persist')]: '1' }],  // without it the shader only flashed (tested 2026-11-29); vanilla ArmorFFSelf* have it
  [0x822, 'SPEL', { EDID: 'PS_Exile', [P('SPIT', 'Target Type')]: 'Target Actor', [P('Effects', '[0]', 'EFIT', 'Magnitude')]: '50' }],
  [0x823, 'MGEF', { EDID: 'PS_ExileEffect', [P(D, 'Delivery')]: 'Target Actor', [P(D, 'Flags', 'Hostile')]: '1' }],
  [0x825, 'SPEL', { EDID: 'PS_PortalAnchor', [P('SPIT', 'Type')]: 'Lesser Power' }],
  [0x828, 'SPEL', { EDID: 'PS_Recall', FULL: 'Return to Anchor', [P('SPIT', 'Base Cost')]: '100', [P('SPIT', 'Half-cost Perk')]: 'ConjurationAdept50' }],
  [0x82B, 'SPEL', { EDID: 'PS_ExileMark', [P('SPIT', 'Type')]: 'Lesser Power' }],
  [0x82E, 'SPEL', { EDID: 'PS_MapPortal', [P('SPIT', 'Type')]: 'Lesser Power' }],
  [0x812, 'BOOK', { EDID: 'PS_SpellTomePortalFocus', FULL: 'Spell Tome: Portal Focus', [P('DATA', 'Flags', 'Teaches Spell')]: '1',
    [P('DATA', 'Teaches')]: 'PS_PortalFocus' }],
  [0x830, 'BOOK', { EDID: 'PS_SpellTomeMapPortal', [P('DATA', 'Teaches')]: 'PS_MapPortal', [P('DATA', 'Value')]: '1300' }],
  [0x831, 'BOOK', { EDID: 'PS_SpellTomeBluePortal', [P('DATA', 'Teaches')]: 'PS_BluePortal' }],
  [0x832, 'BOOK', { EDID: 'PS_SpellTomeOrangePortal', [P('DATA', 'Teaches')]: 'PS_OrangePortal' }],
  [0x833, 'ACTI', { EDID: 'PS_PortalSphereGhost', [P('Model', 'MODL')]: 'PortalSpherePurple.nif' }],
  [0x834, 'ACTI', { EDID: 'PS_PortalDiscBlue', [P('Model', 'MODL')]: 'PortalDiscBlue.nif' }],
  [0x835, 'ACTI', { EDID: 'PS_PortalDiscOrange', [P('Model', 'MODL')]: 'PortalDiscOrange.nif' }],
  [0x836, 'ACTI', { EDID: 'PS_PortalDiscPurple', [P('Model', 'MODL')]: 'PortalDiscPurple.nif' }],
  // Holding cell: the vanilla pattern of MQ201HiddenHoldingContainerREF (persistent chest in a holding cell).
  [0x840, 'CELL', { EDID: 'PS_HoldingCell', [P('DATA', 'Is Interior Cell')]: '1' }],
  [0x841, 'CONT', { EDID: 'PS_PocketChest', FULL: 'Portal Cache' }],
  [0x842, 'REFR', { EDID: 'PS_PocketChestRef', NAME: 'PS_PocketChest', [P('Record Header', 'Record Flags', 'Persistent')]: '1' }],
  [0x843, 'REFR', { EDID: 'PS_RecallAnchorRef', NAME: 'XMarker', [P('Record Header', 'Record Flags', 'Persistent')]: '1' }],
  [0x844, 'REFR', { EDID: 'PS_ExileAnchorRef', NAME: 'XMarker', [P('Record Header', 'Record Flags', 'Persistent')]: '1' }],
  // Map Portal's two-way link: departure / arrival points.
  [0x845, 'REFR', { EDID: 'PS_GateOriginRef', NAME: 'XMarker', [P('Record Header', 'Record Flags', 'Persistent')]: '1' }],
  [0x846, 'REFR', { EDID: 'PS_GateDestRef', NAME: 'XMarker', [P('Record Header', 'Record Flags', 'Persistent')]: '1' }],
  // Reflection Ward (folded in): Steadfast Ward's shape, Script effect, no dome art (the plugin draws a portal circle).
  [0x850, 'SPEL', { EDID: 'PS_ReflectionWard', [P('SPIT', 'Cast Type')]: 'Concentration', [P('SPIT', 'Half-cost Perk')]: 'ConjurationApprentice25',
    [P('Effects', '[0]', 'EFID')]: 'PS_ReflectionWardEffect', [P('Effects', '[1]', 'EFIT', 'Magnitude')]: '60' }],
  [0x851, 'MGEF', { EDID: 'PS_ReflectionWardEffect', [P(D, 'Archtype')]: 'Accumulate Magnitude', [P(D, 'Magic Skill')]: 'Conjuration', [P(D, 'Hit Effect Art')]: 'NULL',
    [P(D, 'Casting Art')]: 'WardInHandFX' }],
  [0x81A, 'MGEF', { EDID: 'PS_PocketDimensionEffect', FULL: 'Portal Cache', [P(D, 'Magic Skill')]: 'Conjuration' }],
  [0x826, 'MGEF', { EDID: 'PS_PortalAnchorEffect', [P(D, 'Magic Skill')]: 'Conjuration' }],
  [0x82C, 'MGEF', { EDID: 'PS_ExileMarkEffect', [P(D, 'Magic Skill')]: 'Conjuration' }],
  [0x82F, 'MGEF', { EDID: 'PS_MapPortalEffect', [P(D, 'Magic Skill')]: 'Conjuration' }],
  [0x864, 'SPEL', { EDID: 'PS_ClosePortals', FULL: 'Close Portals', [P('SPIT', 'Type')]: 'Lesser Power', [P('Effects', '[0]', 'EFID')]: 'PS_ClosePortalsEffect' }],
  [0x865, 'MGEF', { EDID: 'PS_ClosePortalsEffect', [P(D, 'Archtype')]: 'Script', [P(D, 'Magic Skill')]: 'Conjuration' }],
  [0x866, 'BOOK', { EDID: 'PS_SpellTomeClosePortals', [P('DATA', 'Teaches')]: 'PS_ClosePortals', [P('DATA', 'Value')]: '100' }],
  // Falling Stone (2026-10-19): a hostile Target Actor bolt; the plugin opens the portal and drops the stone.
  [0x867, 'SPEL', { EDID: 'PS_FallingStone', FULL: 'Falling Stone', [P('SPIT', 'Type')]: 'Spell', [P('SPIT', 'Target Type')]: 'Target Actor', [P('SPIT', 'Base Cost')]: '60',
    [P('SPIT', 'Half-cost Perk')]: 'ConjurationApprentice25', [P('Effects', '[0]', 'EFID')]: 'PS_FallingStoneEffect', [P('Effects', '[0]', 'EFIT', 'Magnitude')]: '40' }],
  [0x868, 'MGEF', { EDID: 'PS_FallingStoneEffect', [P(D, 'Archtype')]: 'Script', [P(D, 'Magic Skill')]: 'Conjuration', [P(D, 'Minimum Skill Level')]: '25',
    [P(D, 'Delivery')]: 'Target Actor', [P(D, 'Flags', 'Hostile')]: '<missing>', [P(D, 'Projectile')]: 'PS_FallingStoneProjectile', [P(D, 'Skill Usage Multiplier')]: '0.000000' }],
  [0x869, 'PROJ', { EDID: 'PS_FallingStoneProjectile', [P('DATA', 'Type')]: 'Missile', [P('DATA', 'Speed')]: '3500.000000', [P('DATA', 'Range')]: '2100.000000' }],
  [0x86C, 'SPEL', { EDID: 'PS_FallingStoneStrike', [P('Effects', '[0]', 'EFIT', 'Magnitude')]: '40', [P('SPIT', 'Target Type')]: 'Target Actor', [P('Effects', '[0]', 'EFID')]: 'PS_FallingStoneStrikeEffect' }],
  [0x86D, 'MGEF', { EDID: 'PS_FallingStoneStrikeEffect', [P(D, 'Archtype')]: 'Value Modifier', [P(D, 'Actor Value')]: 'Health', [P(D, 'Flags', 'Detrimental')]: '1', [P(D, 'Delivery')]: 'Target Actor', [P(D, 'Flags', 'Hostile')]: '1', [P(D, 'Skill Usage Multiplier')]: '0.000000' }],
  [0x86A, 'ACTI', { EDID: 'PS_FallingStoneRock', [P('Model', 'MODL')]: 'PortalSpheres' + B + 'FallingStone.nif', FULL: '<missing>', VMAD: '<missing>' }],
  [0x86B, 'BOOK', { EDID: 'PS_SpellTomeFallingStone', FULL: 'Spell Tome: Falling Stone', [P('DATA', 'Teaches')]: 'PS_FallingStone', [P('Model', 'MODL')]: 'SpellTomeConjurationLowPoly.nif' }],
  [0x852, 'BOOK', { EDID: 'PS_SpellTomeReflectionWard', [P('DATA', 'Teaches')]: 'PS_ReflectionWard', [P('Model', 'MODL')]: 'SpellTomeConjurationLowPoly.nif' }],
  // Every tome looks like a Conjuration tome (2026-10-15).
  [0x812, 'BOOK', { [P('Model', 'MODL')]: 'SpellTomeConjurationLowPoly.nif', INAM: 'HighPolyConjurationBook' }],
  [0x815, 'BOOK', { [P('Model', 'MODL')]: 'SpellTomeConjurationLowPoly.nif', INAM: 'HighPolyConjurationBook' }],
  [0x818, 'BOOK', { [P('Model', 'MODL')]: 'SpellTomeConjurationLowPoly.nif', INAM: 'HighPolyConjurationBook' }],
  [0x81B, 'BOOK', { [P('Model', 'MODL')]: 'SpellTomeConjurationLowPoly.nif', INAM: 'HighPolyConjurationBook' }],
  [0x81E, 'BOOK', { [P('Model', 'MODL')]: 'SpellTomeConjurationLowPoly.nif', INAM: 'HighPolyConjurationBook' }],
  [0x821, 'BOOK', { [P('Model', 'MODL')]: 'SpellTomeConjurationLowPoly.nif', INAM: 'HighPolyConjurationBook' }],
  [0x824, 'BOOK', { [P('Model', 'MODL')]: 'SpellTomeConjurationLowPoly.nif', INAM: 'HighPolyConjurationBook' }],
  [0x827, 'BOOK', { [P('Model', 'MODL')]: 'SpellTomeConjurationLowPoly.nif', INAM: 'HighPolyConjurationBook' }],
  [0x82A, 'BOOK', { FULL: 'Spell Tome: Return to Anchor', [P('Model', 'MODL')]: 'SpellTomeConjurationLowPoly.nif', INAM: 'HighPolyConjurationBook' }],
  [0x82D, 'BOOK', { [P('Model', 'MODL')]: 'SpellTomeConjurationLowPoly.nif', INAM: 'HighPolyConjurationBook' }],
  [0x830, 'BOOK', { [P('Model', 'MODL')]: 'SpellTomeConjurationLowPoly.nif', INAM: 'HighPolyConjurationBook' }],
  [0x831, 'BOOK', { [P('Model', 'MODL')]: 'SpellTomeConjurationLowPoly.nif', INAM: 'HighPolyConjurationBook' }],
  [0x832, 'BOOK', { [P('Model', 'MODL')]: 'SpellTomeConjurationLowPoly.nif', INAM: 'HighPolyConjurationBook' }],
  [0x852, 'BOOK', { [P('Model', 'MODL')]: 'SpellTomeConjurationLowPoly.nif', INAM: 'HighPolyConjurationBook' }],
  // Ohniel, the falling wizard (2026-10-15). Face/body/voice from the vanilla Bosmer corpse via Use Traits.
  [0x853, 'NPC_', { EDID: 'PS_Ohniel', FULL: 'Ohniel', TPLT: 'TreasCorpseCommonerWoodElfMale', RNAM: 'WoodElfRace',
    [P('ACBS', 'Template Flags', 'Use Traits')]: '1', [P('ACBS', 'Flags', 'Unique')]: '1',
    [P('ACBS', 'Flags', 'Female')]: '<missing>', CNAM: 'CombatMageConjurer', DOFT: 'PS_OhnielOutfit', COCT: '20',
    [P('Items', '[15]', 'CNTO', 'Item')]: 'PS_OhnielJournal', [P('Items', '[0]', 'CNTO', 'Item')]: 'PS_LongFallBoots' }],
  [0x854, 'OTFT', { EDID: 'PS_OhnielOutfit', [P('INAM', '[0]')]: 'ClothesPrisonerShoes', [P('INAM', '[1]')]: 'ClothesFineClothes01Variant',
    [P('INAM', '[2]')]: 'EnchCircletConjuration02' }],
  [0x855, 'BOOK', { EDID: 'PS_OhnielJournal', FULL: "Ohniel's Journal", [P('Model', 'MODL')]: 'JournalLowPoly01.nif', INAM: 'HighPolyJournal',
    DESC: 'Gladis, the Enchanter' }],
  [0x856, 'ACHR', { EDID: 'PS_OhnielRef', NAME: 'PS_Ohniel', [P('Record Header', 'Record Flags', 'Persistent')]: '1' }],
  [0x857, 'SNDR', { EDID: 'PS_OhnielScreamSD', CNAM: '0A 54 EF 1E', ONAM: 'SOMMono08000', GNAM: 'AudioCategoryVOC',
    [P('Sounds', '[0]', 'ANAM')]: 'Data' + B + 'Sound' + B + 'FX' + B + 'PortalSpheres' + B + 'OhnielScream.xwm' }],
  [0x858, 'SNDR', { EDID: 'PS_OhnielImpactSD', CNAM: '0A 54 EF 1E', ONAM: 'SOMMono06000_verb', [P('Sounds', '[2]', 'ANAM')]: 'NPC_Kill_Bodyfall_03.wav' }],
  // Blue / Orange Rune (2026-10-16): SPEL -> MGEF (Script) -> PROJ (missile, like the portal bolts); the plugin lays ACTI 85F/860.
  [0x859, 'SPEL', { EDID: 'PS_BlueRune', FULL: 'Blue Rune', [P('SPIT', 'Charge Time')]: '0.050000', [P('SPIT', 'Cast Type')]: 'Fire and Forget', [P('SPIT', 'Target Type')]: 'Aimed',
    [P('SPIT', 'Base Cost')]: '30', [P('SPIT', 'Half-cost Perk')]: 'ConjurationNovice00', [P('Effects', '[0]', 'EFID')]: 'PS_BlueRuneEffect' }],
  [0x85A, 'SPEL', { EDID: 'PS_OrangeRune', FULL: 'Orange Rune', [P('SPIT', 'Charge Time')]: '0.050000', [P('Effects', '[0]', 'EFID')]: 'PS_OrangeRuneEffect' }],
  [0x85B, 'MGEF', { EDID: 'PS_BlueRuneEffect', FULL: 'Blue Rune', [P(D, 'Archtype')]: 'Script', [P(D, 'Magic Skill')]: 'Conjuration',
    [P(D, 'Projectile')]: 'PS_BlueRuneProjectile', [P(D, 'Explosion')]: 'NULL', DNAM: 'Lays a blue rune flat on the floor, wall or ceiling' }],
  [0x85C, 'MGEF', { EDID: 'PS_OrangeRuneEffect', [P(D, 'Archtype')]: 'Script', [P(D, 'Projectile')]: 'PS_OrangeRuneProjectile' }],
  [0x85D, 'PROJ', { EDID: 'PS_BlueRuneProjectile', [P('DATA', 'Type')]: 'Missile', [P('DATA', 'Gravity')]: '0.000000', [P('DATA', 'Explosion')]: 'NULL' }],
  [0x85E, 'PROJ', { EDID: 'PS_OrangeRuneProjectile', [P('DATA', 'Type')]: 'Missile', [P('DATA', 'Explosion')]: 'NULL' }],
  [0x863, 'PROJ', { EDID: 'PS_DisarmPortalProjectile', [P('DATA', 'Type')]: 'Cone', [P('DATA', 'Range')]: '2100.000000' }],
  [0x85F, 'ACTI', { EDID: 'PS_RuneBlue', [P('Model', 'MODL')]: 'PortalSpheres' + B + 'RuneBlue.nif', FULL: '<missing>' }],
  [0x860, 'ACTI', { EDID: 'PS_RuneOrange', [P('Model', 'MODL')]: 'PortalSpheres' + B + 'RuneOrange.nif', FULL: '<missing>' }],
  [0x861, 'BOOK', { EDID: 'PS_SpellTomeBlueRune', FULL: 'Spell Tome: Blue Rune', [P('DATA', 'Teaches')]: 'PS_BlueRune' }],
  [0x862, 'BOOK', { EDID: 'PS_SpellTomeOrangeRune', FULL: 'Spell Tome: Orange Rune', [P('DATA', 'Teaches')]: 'PS_OrangeRune' }],
  // Portal Trap: Mouth / Tail (2026-11-20): a copy of the runes (own SPEL/MGEF/PROJ/BOOK, the rune discs), to get fall-through
  // behaviour. Ohniel carries the trap tomes instead of the rune tomes (runes hidden, kept for switching back); items sort by FormID.
  [0x86E, 'SPEL', { EDID: 'PS_PortalTrapMouth', FULL: 'Portal Trap: Mouth', [P('SPIT', 'Charge Time')]: '0.050000', [P('SPIT', 'Cast Type')]: 'Fire and Forget', [P('SPIT', 'Target Type')]: 'Aimed',
    [P('SPIT', 'Base Cost')]: '30', [P('SPIT', 'Half-cost Perk')]: 'ConjurationNovice00', [P('Effects', '[0]', 'EFID')]: 'PS_PortalTrapMouthEffect' }],
  [0x86F, 'SPEL', { EDID: 'PS_PortalTrapTail', FULL: 'Portal Trap: Tail', [P('SPIT', 'Charge Time')]: '0.050000', [P('Effects', '[0]', 'EFID')]: 'PS_PortalTrapTailEffect' }],
  [0x870, 'MGEF', { EDID: 'PS_PortalTrapMouthEffect', FULL: 'Portal Trap: Mouth', [P(D, 'Archtype')]: 'Script', [P(D, 'Magic Skill')]: 'Conjuration',
    [P(D, 'Projectile')]: 'PS_PortalTrapMouthProjectile', [P(D, 'Explosion')]: 'NULL', DNAM: 'Lays the Mouth of a portal trap flat on the floor, wall or ceiling' }],
  [0x871, 'MGEF', { EDID: 'PS_PortalTrapTailEffect', FULL: 'Portal Trap: Tail', DNAM: 'It is the way out only', [P(D, 'Archtype')]: 'Script', [P(D, 'Projectile')]: 'PS_PortalTrapTailProjectile' }],
  [0x872, 'PROJ', { EDID: 'PS_PortalTrapMouthProjectile', [P('DATA', 'Type')]: 'Missile', [P('DATA', 'Gravity')]: '0.000000', [P('DATA', 'Explosion')]: 'NULL' }],
  [0x873, 'PROJ', { EDID: 'PS_PortalTrapTailProjectile', [P('DATA', 'Type')]: 'Missile', [P('DATA', 'Explosion')]: 'NULL' }],
  [0x874, 'BOOK', { EDID: 'PS_SpellTomePortalTrapMouth', FULL: 'Spell Tome: Portal Trap: Mouth', [P('DATA', 'Teaches')]: 'PS_PortalTrapMouth' }],
  [0x875, 'BOOK', { EDID: 'PS_SpellTomePortalTrapTail', FULL: 'Spell Tome: Portal Trap: Tail', [P('DATA', 'Teaches')]: 'PS_PortalTrapTail' }],
  [0x876, 'ACTI', { EDID: 'PS_PortalTrapMouthFX', [P('Model', 'MODL')]: 'PortalSpheres' + B + 'TrapMouthFX.nif' }],
  [0x877, 'ACTI', { EDID: 'PS_PortalTrapTailFX', [P('Model', 'MODL')]: 'PortalSpheres' + B + 'TrapTailFX.nif' }],
  [0x88A, 'ACTI', { EDID: 'PS_PortalTrapWispsTail', [P('Model', 'MODL')]: 'PortalSpheres' + B + 'TrapWispsTail.nif' }],
  // Hollow Body spots: a full-body membrane like vanilla MagicArmorOakFleshFXS (blend, Z test 7 = Oakflesh's), but alpha
  // from the texture (no palette, no Membrane Grayscale Alpha: that would make the black spots transparent). make_spot_skin.py
  [0x88B, 'EFSH', { EDID: 'PS_HollowBodySpotsFXS', ICON: 'Effects' + B + 'PSSpotSkin.dds', NAM8: '',
    [P('DATA', 'Membrane Shader - Source Blend Mode')]: 'Source Alpha', [P('DATA', 'Membrane Shader - Dest Blend Mode')]: 'Source Inverted Alpha',
    [P('DATA', 'Membrane Shader - Z Test Function')]: 'Greater Than or Equal To', [P('DATA', 'Flags', 'Membrane Grayscale Alpha')]: '<missing>',
    [P('DATA', 'Fill/Texture Effect - Texture Scale (U)')]: '1.0', [P('DATA', 'Fill/Texture Effect - Texture Scale (V)')]: '1.0',
    [P('DATA', 'Fill/Texture Effect - Texture Animation Speed (U)')]: '0.04', [P('DATA', 'Fill/Texture Effect - Texture Animation Speed (V)')]: '0.07',
    [P('DATA', 'Fill/Texture Effect - Presistent Alpha Ratio')]: '1.0' }],  // spots drift like Oakflesh's ShieldSpellFXS (-0.45/0.1)
  // Immersive Roleplay (2026-11-30, Roleplay.cpp): a copy of the spots for a permanent ability, and a hidden disease that
  // only makes GetDisease true (vanilla WICommentDiseased "You look sick" greetings). Both effects hidden from the UI.
  [0x88C, 'EFSH', { EDID: 'PS_ImmersiveSpotsFXS', ICON: 'Effects' + B + 'PSSpotSkin.dds',
    [P('DATA', 'Fill/Texture Effect - Texture Animation Speed (U)')]: '0.04' }],
  [0x88D, 'MGEF', { EDID: 'PS_ImmersiveSpotsEffect', [P(D, 'Archtype')]: 'Script', [P(D, 'Casting Type')]: 'Constant Effect',
    [P(D, 'Delivery')]: 'Self', [P(D, 'Hit Shader')]: 'PS_ImmersiveSpotsFXS', [P(D, 'Flags', 'Hide in UI')]: '1',
    [P(D, 'Flags', 'FX Persist')]: '1', [P(D, 'Flags', 'Hostile')]: '<missing>' }],
  [0x88E, 'SPEL', { EDID: 'PS_ImmersiveSpots', [P('SPIT', 'Type')]: 'Ability', [P('SPIT', 'Cast Type')]: 'Constant Effect',
    [P('SPIT', 'Target Type')]: 'Self', [P('Effects', '[0]', 'EFID')]: 'PS_ImmersiveSpotsEffect' }],
  [0x88F, 'MGEF', { EDID: 'PS_ImmersiveSicknessEffect', [P(D, 'Archtype')]: 'Script', [P(D, 'Casting Type')]: 'Constant Effect',
    [P(D, 'Delivery')]: 'Self', [P(D, 'Hit Shader')]: 'NULL', [P(D, 'Flags', 'Hide in UI')]: '1', [P(D, 'Flags', 'Hostile')]: '<missing>' }],
  [0x890, 'SPEL', { EDID: 'PS_ImmersiveSickness', [P('SPIT', 'Type')]: 'Disease', [P('SPIT', 'Cast Type')]: 'Constant Effect',
    [P('SPIT', 'Target Type')]: 'Self', [P('Effects', '[0]', 'EFID')]: 'PS_ImmersiveSicknessEffect' }],
  [0x853, 'NPC_', { [P('Items', '[18]', 'CNTO', 'Item')]: 'PS_SpellTomePortalTrapMouth', [P('Items', '[19]', 'CNTO', 'Item')]: 'PS_SpellTomePortalTrapTail' }],
];

(async () => {
  const sandbox = process.argv[2];
  xelib.init(); xelib.setLanguage('English');
  xelib.setGamePath(sandbox.endsWith('/') ? sandbox : sandbox + '/');
  xelib.setGameMode(xelib.GM_SSE);
  xelib.loadPlugins('Skyrim.esm\nPortalSpheres.esp', true, false);
  await xelib.waitForLoader(120000);
  const fh = xelib.fileByName('PortalSpheres.esp');
  console.log('header: version', gv(fh, P('File Header', 'HEDR', 'Version')), '| flags', gv(fh, P('File Header', 'Record Header', 'Record Flags')),
              '| masters', gv(fh, P('File Header', 'Master Files', '[0]', 'MAST')));
  let bad = 0;
  for (const [id, sig, exp] of EXPECT) {
    let r;
    // file-relative FormID: top byte = this file's own index among its masters (= master count)
    const own = (1 << 24) >>> 0;
    try { r = xelib.getRecord(fh, (own | id) >>> 0); } catch { r = 0; }
    if (!r) { console.log(`MISSING ${sig} ${id.toString(16)}`); bad++; continue; }
    for (const [p, want] of Object.entries(exp)) {
      const got = gv(r, p);
      const ok = got.includes(want);
      if (!ok) bad++;
      console.log(`${ok ? ' ok ' : 'FAIL'} ${sig} ${id.toString(16)} ${p} = ${got}${ok ? '' : `   (want ~ ${want})`}`);
    }
  }
  console.log(bad ? `RESULT: ${bad} mismatch(es)` : 'RESULT: all expectations met');
  process.exit(bad ? 1 : 0);
})().catch(e => { console.error('ERR', e); process.exit(2); });
