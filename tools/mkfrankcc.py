#!/usr/bin/env python3
"""mkfrankcc.py - FRANKEN-Verter's country file FRNKCC.BIN: the caller's country as an ISO 3166-1 alpha-2 code, from
a DMR / P25 radio ID (its MCC prefix) or from a received call sign (its ITU prefix: YSF, M17, and NXDN through the
call sign NXDNID.BIN gives). Copy FRNKCC.BIN next to FRANKEN.APP in \\IC-705\\Apps\\. No RadioID data: it is the same
file for everybody, and the public card carries it.

    python3 tools/mkfrankcc.py OUT.BIN         write the file
    python3 tools/mkfrankcc.py --call CALL ... the country of call signs (the reference apps/common/dv_country.h is
                                               tested against, apps/franken2/test/fkhost.c)
    python3 tools/mkfrankcc.py --id ID ...     the country of DMR / P25 radio IDs
    python3 tools/mkfrankcc.py --report        every ITU series and what it resolves to

PORTED 2026-12-24 from the TH-D74 FrankenVerter (own code, same owner): the MCC table of its tools/fvflag.py
(fetched 2026-12-14 through billycrawl from DMR-MARC "Subscriber and Repeater Numbering Scheme", the W9CR wiki "DMR
IDs", N6JET's MCC / prefix guide and mcc-mnc-lookup.com; FrankenVerter docs/CALLERID.md section 5) and the ITU
Radio Regulations Appendix 42 call sign series of its tools/fvpfx.py (https://www.itu.int/gladapp/Allocation/CallSigns,
fetched 2026-12-23 through billycrawl, 310 rows transcribed by program; sha256 of the fetched markdown
11f5c64d0587022854eae68cf556a5b81cb178906345b427981ee51157b8f7e7). The data below was copied from those two files by
program, not typed. What the TH-D74 draws as a 16 x 11 flag glyph the IC-705 writes as the two letters (its screen
has the room, and two letters never pass for another country's flag).

THE ID -> COUNTRY RULE (DMR-MARC numbering, FrankenVerter docs/CALLERID.md section 4):
  1,000,000 <= id <= 9,999,999: MCC = id / 10000 (subscriber XXXYZZZ); 100,000 <= id <= 999,999: MCC = id / 1000
  (repeater XXXYWW); anything else has no country. MCC 310-317 are all the US (313-315 and 317 were invented by DMR),
  262-264 Germany, 234-235 the UK. One conflict is carried, not resolved: DMR lists Sri Lanka as 413 and 414, the ITU
  has 414 as Myanmar; the table keeps the ITU's.

HOW A CALL SIGN IS READ (FrankenVerter docs/CALLERID.md section 6.3):
  * cut at the first character that is not A-Z, 0-9 or '/' (YSF space padding, a Wires-X node's -ND, M17's module
    letter), lower case read as upper;
  * '/' splits it. /P /M /A /QRP are dropped; /MM and /AM (maritime / aeronautical mobile) are in no country: none;
  * one part left: the call. Two: a lone digit after the call (N0CALL/4) is a call area and the call stands; otherwise
    the SHORTER part is the prefix, the leading one on a tie (DL/N0CALL -> DE, N0CALL/VE3 -> CA, EA8/DL0CALL -> ES);
  * the part must hold a letter (an all-digit field is a DMR ID relayed into YSF);
  * longest prefix wins: 3DA-3DM / 3DN-3DZ and SSA-SSM / SSN-SSZ match on three characters, every other series on
    two, and a letter the ITU allocates whole (2 F G I K M N R W) also on one (K0CALL, N0CALL, G0CALL need it).
Resolving to none on purpose: 4U (UN), 4Y (ICAO), C7 (WMO), HV (Vatican) and E4 (Palestine) have no MCC in the list;
BM-BQ and BU-BX are China's by Appendix 42 but used by Taiwan's stations (either code would be wrong for some).

FRNKCC.BIN (version 1), every country entry two ASCII bytes (the ISO code), 00 00 = none:
  0     "FRCC", u8 version 1, u8 n3 (rows of the third-letter table), 10 bytes 0
  16    MCC 200..799: 600 entries                                           (dv_country.h DVC_MCC)
  1216  call sign start [first][second], 36 x 36 entries, characters 0-9 A-Z; "**" = look at the third letter
  3808  n3 rows of 6 bytes: first, second, third lo, third hi (0-35), ISO code
One lookup is one or two small reads (apps/common/dv_country.h); the app keeps nothing of it in RAM.

SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""
import struct, sys

MCC = [
    (202, 'GR'), (204, 'NL'), (206, 'BE'), (208, 'FR'), (212, 'MC'), (213, 'AD'), (214, 'ES'), (216, 'HU'),
    (218, 'BA'), (219, 'HR'), (220, 'RS'), (221, 'XK'), (222, 'IT'), (226, 'RO'), (228, 'CH'), (230, 'CZ'),
    (231, 'SK'), (232, 'AT'), (234, 'GB'), (235, 'GB'), (238, 'DK'), (240, 'SE'), (242, 'NO'), (244, 'FI'),
    (246, 'LT'), (247, 'LV'), (248, 'EE'), (250, 'RU'), (255, 'UA'), (257, 'BY'), (259, 'MD'), (260, 'PL'),
    (262, 'DE'), (263, 'DE'), (264, 'DE'), (266, 'GI'), (268, 'PT'), (270, 'LU'), (272, 'IE'), (274, 'IS'),
    (276, 'AL'), (278, 'MT'), (280, 'CY'), (282, 'GE'), (283, 'AM'), (284, 'BG'), (286, 'TR'), (288, 'FO'),
    (290, 'GL'), (292, 'SM'), (293, 'SI'), (294, 'MK'), (295, 'LI'), (297, 'ME'), (302, 'CA'), (308, 'PM'),
    (310, 'US'), (311, 'US'), (312, 'US'), (313, 'US'), (314, 'US'), (315, 'US'), (316, 'US'), (317, 'US'),
    (330, 'PR'), (332, 'VI'), (334, 'MX'), (338, 'JM'), (340, 'GP'), (342, 'BB'), (344, 'AG'), (346, 'KY'),
    (348, 'VG'), (350, 'BM'), (352, 'GD'), (354, 'MS'), (356, 'KN'), (358, 'LC'), (360, 'VC'), (362, 'CW'),
    (363, 'AW'), (364, 'BS'), (365, 'AI'), (366, 'DM'), (368, 'CU'), (370, 'DO'), (372, 'HT'), (374, 'TT'),
    (376, 'TC'), (400, 'AZ'), (401, 'KZ'), (402, 'BT'), (404, 'IN'), (405, 'IN'), (410, 'PK'), (412, 'AF'),
    (413, 'LK'), (414, 'MM'), (415, 'LB'), (416, 'JO'), (417, 'SY'), (418, 'IQ'), (419, 'KW'), (420, 'SA'),
    (421, 'YE'), (422, 'OM'), (424, 'AE'), (425, 'IL'), (426, 'BH'), (427, 'QA'), (428, 'MN'), (429, 'NP'),
    (430, 'AE'), (432, 'IR'), (434, 'UZ'), (436, 'TJ'), (437, 'KG'), (438, 'TM'), (440, 'JP'), (441, 'JP'),
    (450, 'KR'), (452, 'VN'), (454, 'HK'), (455, 'MO'), (456, 'KH'), (457, 'LA'), (460, 'CN'), (466, 'TW'),
    (467, 'KP'), (470, 'BD'), (472, 'MV'), (502, 'MY'), (505, 'AU'), (510, 'ID'), (514, 'TL'), (515, 'PH'),
    (520, 'TH'), (525, 'SG'), (528, 'BN'), (530, 'NZ'), (535, 'GU'), (536, 'NR'), (537, 'PG'), (539, 'TO'),
    (540, 'SB'), (541, 'VU'), (542, 'FJ'), (543, 'WF'), (544, 'AS'), (545, 'KI'), (546, 'NC'), (547, 'PF'),
    (548, 'CK'), (549, 'WS'), (550, 'FM'), (551, 'MH'), (552, 'PW'), (553, 'TV'), (554, 'TK'), (555, 'NU'),
    (602, 'EG'), (603, 'DZ'), (604, 'MA'), (605, 'TN'), (606, 'LY'), (607, 'GM'), (608, 'SN'), (609, 'MR'),
    (610, 'ML'), (611, 'GN'), (612, 'CI'), (613, 'BF'), (614, 'NE'), (615, 'TG'), (616, 'BJ'), (617, 'MU'),
    (618, 'LR'), (619, 'SL'), (620, 'GH'), (621, 'NG'), (622, 'TD'), (623, 'CF'), (624, 'CM'), (625, 'CV'),
    (626, 'ST'), (627, 'GQ'), (628, 'GA'), (629, 'CG'), (630, 'CD'), (631, 'AO'), (632, 'GW'), (633, 'SC'),
    (634, 'SD'), (635, 'RW'), (636, 'ET'), (637, 'SO'), (638, 'DJ'), (639, 'KE'), (640, 'TZ'), (641, 'UG'),
    (642, 'BI'), (643, 'MZ'), (645, 'ZM'), (646, 'MG'), (647, 'TF'), (648, 'ZW'), (649, 'NA'), (650, 'MW'),
    (651, 'LS'), (652, 'BW'), (653, 'SZ'), (654, 'KM'), (655, 'ZA'), (657, 'ER'), (658, 'SH'), (659, 'SS'),
    (702, 'BZ'), (704, 'GT'), (706, 'SV'), (708, 'HN'), (710, 'NI'), (712, 'CR'), (714, 'PA'), (716, 'PE'),
    (722, 'AR'), (724, 'BR'), (730, 'CL'), (732, 'CO'), (734, 'VE'), (736, 'BO'), (738, 'GY'), (740, 'EC'),
    (742, 'GF'), (744, 'PY'), (746, 'SR'), (748, 'UY'), (750, 'FK'),
]
ITU_SERIES = [
    ('2A-2Z', 'United Kingdom of Great Britain and Northern Ireland'),
    ('3A', 'Monaco (Principality of)'),
    ('3B', 'Mauritius (Republic of)'),
    ('3C', 'Equatorial Guinea (Republic of)'),
    ('3DA-3DM', 'Eswatini (Kingdom of)'),
    ('3DN-3DZ', 'Fiji (Republic of)'),
    ('3E-3F', 'Panama (Republic of)'),
    ('3G', 'Chile'),
    ('3H-3U', "China (People's Republic of)"),
    ('3V', 'Tunisia'),
    ('3W', 'Viet Nam (Socialist Republic of)'),
    ('3X', 'Guinea (Republic of)'),
    ('3Y', 'Norway'),
    ('3Z', 'Poland (Republic of)'),
    ('4A-4C', 'Mexico'),
    ('4D-4I', 'Philippines (Republic of the)'),
    ('4J-4K', 'Azerbaijan (Republic of)'),
    ('4L', 'Georgia'),
    ('4M', 'Venezuela (Bolivarian Republic of)'),
    ('4O', 'Montenegro'),
    ('4P-4S', 'Sri Lanka (Democratic Socialist Republic of)'),
    ('4T', 'Peru'),
    ('4U', 'United Nations'),
    ('4V', 'Haiti (Republic of)'),
    ('4W', 'Timor-Leste (Democratic Republic of)'),
    ('4X', 'Israel (State of)'),
    ('4Y', 'International Civil Aviation Organization'),
    ('4Z', 'Israel (State of)'),
    ('5A', 'Libya (State of)'),
    ('5B', 'Cyprus (Republic of)'),
    ('5C-5G', 'Morocco (Kingdom of)'),
    ('5H-5I', 'Tanzania (United Republic of)'),
    ('5J-5K', 'Colombia (Republic of)'),
    ('5L-5M', 'Liberia (Republic of)'),
    ('5N-5O', 'Nigeria (Federal Republic of)'),
    ('5P-5Q', 'Denmark'),
    ('5R-5S', 'Madagascar (Republic of)'),
    ('5T', 'Mauritania (Islamic Republic of)'),
    ('5U', 'Niger (Republic of the)'),
    ('5V', 'Togolese Republic'),
    ('5W', 'Samoa (Independent State of)'),
    ('5X', 'Uganda (Republic of)'),
    ('5Y-5Z', 'Kenya (Republic of)'),
    ('6A-6B', 'Egypt (Arab Republic of)'),
    ('6C', 'Syrian Arab Republic'),
    ('6D-6J', 'Mexico'),
    ('6K-6N', 'Korea (Republic of)'),
    ('6O', 'Somalia (Federal Republic of)'),
    ('6P-6S', 'Pakistan (Islamic Republic of)'),
    ('6T-6U', 'Sudan (Republic of the)'),
    ('6V-6W', 'Senegal (Republic of)'),
    ('6X', 'Madagascar (Republic of)'),
    ('6Y', 'Jamaica'),
    ('6Z', 'Liberia (Republic of)'),
    ('7A-7I', 'Indonesia (Republic of)'),
    ('7J-7N', 'Japan'),
    ('7O', 'Yemen (Republic of)'),
    ('7P', 'Lesotho (Kingdom of)'),
    ('7Q', 'Malawi'),
    ('7R', "Algeria (People's Democratic Republic of)"),
    ('7S', 'Sweden'),
    ('7T-7Y', "Algeria (People's Democratic Republic of)"),
    ('7Z', 'Saudi Arabia (Kingdom of)'),
    ('8A-8I', 'Indonesia (Republic of)'),
    ('8J-8N', 'Japan'),
    ('8O', 'Botswana (Republic of)'),
    ('8P', 'Barbados'),
    ('8Q', 'Maldives (Republic of)'),
    ('8R', 'Guyana'),
    ('8S', 'Sweden'),
    ('8T-8Y', 'India (Republic of)'),
    ('8Z', 'Saudi Arabia (Kingdom of)'),
    ('9A', 'Croatia (Republic of)'),
    ('9B-9D', 'Iran (Islamic Republic of)'),
    ('9E-9F', 'Ethiopia (Federal Democratic Republic of)'),
    ('9G', 'Ghana'),
    ('9H', 'Malta'),
    ('9I-9J', 'Zambia (Republic of)'),
    ('9K', 'Kuwait (State of)'),
    ('9L', 'Sierra Leone'),
    ('9M', 'Malaysia'),
    ('9N', 'Nepal (Federal Democratic Republic of)'),
    ('9O-9T', 'Democratic Republic of the Congo'),
    ('9U', 'Burundi (Republic of)'),
    ('9V', 'Singapore (Republic of)'),
    ('9W', 'Malaysia'),
    ('9X', 'Rwanda (Republic of)'),
    ('9Y-9Z', 'Trinidad and Tobago'),
    ('A2', 'Botswana (Republic of)'),
    ('A3', 'Tonga (Kingdom of)'),
    ('A4', 'Oman (Sultanate of)'),
    ('A5', 'Bhutan (Kingdom of)'),
    ('A6', 'United Arab Emirates'),
    ('A7', 'Qatar (State of)'),
    ('A8', 'Liberia (Republic of)'),
    ('A9', 'Bahrain (Kingdom of)'),
    ('AA-AL', 'United States of America'),
    ('AM-AO', 'Spain'),
    ('AP-AS', 'Pakistan (Islamic Republic of)'),
    ('AT-AW', 'India (Republic of)'),
    ('AX', 'Australia'),
    ('AY-AZ', 'Argentine Republic'),
    ('BA-BZ', "China (People's Republic of)"),
    ('C2', 'Republic of Naoero'),
    ('C3', 'Andorra (Principality of)'),
    ('C4', 'Cyprus (Republic of)'),
    ('C5', 'Gambia (Republic of the)'),
    ('C6', 'Bahamas (Commonwealth of the)'),
    ('C7', 'World Meteorological Organization'),
    ('C8-C9', 'Mozambique (Republic of)'),
    ('CA-CE', 'Chile'),
    ('CF-CK', 'Canada'),
    ('CL-CM', 'Cuba'),
    ('CN', 'Morocco (Kingdom of)'),
    ('CO', 'Cuba'),
    ('CP', 'Bolivia (Plurinational State of)'),
    ('CQ-CU', 'Portugal'),
    ('CV-CX', 'Uruguay (Eastern Republic of)'),
    ('CY-CZ', 'Canada'),
    ('D2-D3', 'Angola (Republic of)'),
    ('D4', 'Cabo Verde (Republic of)'),
    ('D5', 'Liberia (Republic of)'),
    ('D6', 'Comoros (Union of the)'),
    ('D7-D9', 'Korea (Republic of)'),
    ('DA-DR', 'Germany (Federal Republic of)'),
    ('DS-DT', 'Korea (Republic of)'),
    ('DU-DZ', 'Philippines (Republic of the)'),
    ('E2', 'Thailand'),
    ('E3', 'Eritrea'),
    ('E4', 'State of Palestine (In accordance with Resolution 99 Rev. Dubai, 2018)'),
    ('E5', 'New Zealand - Cook Islands'),
    ('E6', 'New Zealand - Niue'),
    ('E7', 'Bosnia and Herzegovina'),
    ('EA-EH', 'Spain'),
    ('EI-EJ', 'Ireland'),
    ('EK', 'Armenia (Republic of)'),
    ('EL', 'Liberia (Republic of)'),
    ('EM-EO', 'Ukraine'),
    ('EP-EQ', 'Iran (Islamic Republic of)'),
    ('ER', 'Moldova (Republic of)'),
    ('ES', 'Estonia (Republic of)'),
    ('ET', 'Ethiopia (Federal Democratic Republic of)'),
    ('EU-EW', 'Belarus (Republic of)'),
    ('EX', 'Kyrgyz Republic'),
    ('EY', 'Tajikistan (Republic of)'),
    ('EZ', 'Turkmenistan'),
    ('FA-FZ', 'France'),
    ('GA-GZ', 'United Kingdom of Great Britain and Northern Ireland'),
    ('H2', 'Cyprus (Republic of)'),
    ('H3', 'Panama (Republic of)'),
    ('H4', 'Solomon Islands'),
    ('H6-H7', 'Nicaragua'),
    ('H8-H9', 'Panama (Republic of)'),
    ('HA', 'Hungary'),
    ('HB', 'Switzerland (Confederation of)'),
    ('HC-HD', 'Ecuador'),
    ('HE', 'Switzerland (Confederation of)'),
    ('HF', 'Poland (Republic of)'),
    ('HG', 'Hungary'),
    ('HH', 'Haiti (Republic of)'),
    ('HI', 'Dominican Republic'),
    ('HJ-HK', 'Colombia (Republic of)'),
    ('HL', 'Korea (Republic of)'),
    ('HM', "Democratic People's Republic of Korea"),
    ('HN', 'Iraq (Republic of)'),
    ('HO-HP', 'Panama (Republic of)'),
    ('HQ-HR', 'Honduras (Republic of)'),
    ('HS', 'Thailand'),
    ('HT', 'Nicaragua'),
    ('HU', 'El Salvador (Republic of)'),
    ('HV', 'Vatican City State'),
    ('HW-HY', 'France'),
    ('HZ', 'Saudi Arabia (Kingdom of)'),
    ('IA-IZ', 'Italy'),
    ('J2', 'Djibouti (Republic of)'),
    ('J3', 'Grenada'),
    ('J4', 'Greece'),
    ('J5', 'Guinea-Bissau (Republic of)'),
    ('J6', 'Saint Lucia'),
    ('J7', 'Dominica (Commonwealth of)'),
    ('J8', 'Saint Vincent and the Grenadines'),
    ('JA-JS', 'Japan'),
    ('JT-JV', 'Mongolia'),
    ('JW-JX', 'Norway'),
    ('JY', 'Jordan (Hashemite Kingdom of)'),
    ('JZ', 'Indonesia (Republic of)'),
    ('KA-KZ', 'United States of America'),
    ('L2-L9', 'Argentine Republic'),
    ('LA-LN', 'Norway'),
    ('LO-LW', 'Argentine Republic'),
    ('LX', 'Luxembourg'),
    ('LY', 'Lithuania (Republic of)'),
    ('LZ', 'Bulgaria (Republic of)'),
    ('MA-MZ', 'United Kingdom of Great Britain and Northern Ireland'),
    ('NA-NZ', 'United States of America'),
    ('OA-OC', 'Peru'),
    ('OD', 'Lebanon'),
    ('OE', 'Austria'),
    ('OF-OJ', 'Finland'),
    ('OK-OL', 'Czech Republic'),
    ('OM', 'Slovak Republic'),
    ('ON-OT', 'Belgium'),
    ('OU-OZ', 'Denmark'),
    ('P2', 'Papua New Guinea'),
    ('P3', 'Cyprus (Republic of)'),
    ('P4', 'Netherlands (Kingdom of the) - Aruba'),
    ('P5-P9', "Democratic People's Republic of Korea"),
    ('PA-PI', 'Netherlands (Kingdom of the)'),
    ('PJ', 'Netherlands (Kingdom of the) - Bonaire, Sint Eustatius and Saba'),
    ('PJ', 'Netherlands (Kingdom of the) - Curaçao'),
    ('PJ', 'Netherlands (Kingdom of the) - Sint Maarten (Dutch part)'),
    ('PK-PO', 'Indonesia (Republic of)'),
    ('PP-PY', 'Brazil (Federative Republic of)'),
    ('PZ', 'Suriname (Republic of)'),
    ('RA-RZ', 'Russian Federation'),
    ('S2-S3', "Bangladesh (People's Republic of)"),
    ('S5', 'Slovenia (Republic of)'),
    ('S6', 'Singapore (Republic of)'),
    ('S7', 'Seychelles (Republic of)'),
    ('S8', 'South Africa (Republic of)'),
    ('S9', 'Sao Tome and Principe (Democratic Republic of)'),
    ('SA-SM', 'Sweden'),
    ('SN-SR', 'Poland (Republic of)'),
    ('SSA-SSM', 'Egypt (Arab Republic of)'),
    ('SSN-SSZ ST', 'Sudan (Republic of the)'),
    ('SU', 'Egypt (Arab Republic of)'),
    ('SV-SZ', 'Greece'),
    ('T2', 'Tuvalu'),
    ('T3', 'Kiribati (Republic of)'),
    ('T4', 'Cuba'),
    ('T5', 'Somalia (Federal Republic of)'),
    ('T6', 'Afghanistan'),
    ('T7', 'San Marino (Republic of)'),
    ('T8', 'Palau (Republic of)'),
    ('TA-TC', 'Republic of Türkiye'),
    ('TD', 'Guatemala (Republic of)'),
    ('TE', 'Costa Rica'),
    ('TF', 'Iceland'),
    ('TG', 'Guatemala (Republic of)'),
    ('TH', 'France'),
    ('TI', 'Costa Rica'),
    ('TJ', 'Cameroon (Republic of)'),
    ('TK', 'France'),
    ('TL', 'Central African Republic'),
    ('TM', 'France'),
    ('TN', 'Congo (Republic of the)'),
    ('TO-TQ', 'France'),
    ('TR', 'Gabonese Republic'),
    ('TS', 'Tunisia'),
    ('TT', 'Chad (Republic of)'),
    ('TU', "Côte d'Ivoire (Republic of)"),
    ('TV-TX', 'France'),
    ('TY', 'Benin (Republic of)'),
    ('TZ', 'Mali (Republic of)'),
    ('UA-UI', 'Russian Federation'),
    ('UJ-UM', 'Uzbekistan (Republic of)'),
    ('UN-UQ', 'Kazakhstan (Republic of)'),
    ('UR-UZ', 'Ukraine'),
    ('V2', 'Antigua and Barbuda'),
    ('V3', 'Belize'),
    ('V4', 'Saint Kitts and Nevis (Federation of)'),
    ('V5', 'Namibia (Republic of)'),
    ('V6', 'Micronesia (Federated States of)'),
    ('V7', 'Marshall Islands (Republic of the)'),
    ('V8', 'Brunei Darussalam'),
    ('VA-VG', 'Canada'),
    ('VH-VN', 'Australia'),
    ('VO', 'Canada'),
    ('VP-VQ', 'United Kingdom of Great Britain and Northern Ireland'),
    ('VR', "China (People's Republic of) - Hong Kong"),
    ('VS', 'United Kingdom of Great Britain and Northern Ireland'),
    ('VT-VW', 'India (Republic of)'),
    ('VX-VY', 'Canada'),
    ('VZ', 'Australia'),
    ('WA-WZ', 'United States of America'),
    ('XA-XI', 'Mexico'),
    ('XJ-XO', 'Canada'),
    ('XP', 'Denmark'),
    ('XQ-XR', 'Chile'),
    ('XS', "China (People's Republic of)"),
    ('XT', 'Burkina Faso'),
    ('XU', 'Cambodia (Kingdom of)'),
    ('XV', 'Viet Nam (Socialist Republic of)'),
    ('XW', "Lao People's Democratic Republic"),
    ('XX', "China (People's Republic of) - Macao"),
    ('XY-XZ', 'Myanmar (Union of)'),
    ('Y2-Y9', 'Germany (Federal Republic of)'),
    ('YA', 'Afghanistan'),
    ('YB-YH', 'Indonesia (Republic of)'),
    ('YI', 'Iraq (Republic of)'),
    ('YJ', 'Vanuatu (Republic of)'),
    ('YK', 'Syrian Arab Republic'),
    ('YL', 'Latvia (Republic of)'),
    ('YM', 'Republic of Türkiye'),
    ('YN', 'Nicaragua'),
    ('YO-YR', 'Romania'),
    ('YS', 'El Salvador (Republic of)'),
    ('YT-YU', 'Serbia (Republic of)'),
    ('YV-YY', 'Venezuela (Bolivarian Republic of)'),
    ('Z2', 'Zimbabwe (Republic of)'),
    ('Z3', 'North Macedonia (Republic of)'),
    ('Z8', 'South Sudan (Republic of)'),
    ('ZA', 'Albania (Republic of)'),
    ('ZB-ZJ', 'United Kingdom of Great Britain and Northern Ireland'),
    ('ZK-ZM', 'New Zealand'),
    ('ZN-ZO', 'United Kingdom of Great Britain and Northern Ireland'),
    ('ZP', 'Paraguay (Republic of)'),
    ('ZQ', 'United Kingdom of Great Britain and Northern Ireland'),
    ('ZR-ZU', 'South Africa (Republic of)'),
    ('ZV-ZZ', 'Brazil (Federative Republic of)'),
]
ITU_ISO = {

    'Afghanistan': 'AF',
    'Albania (Republic of)': 'AL',
    "Algeria (People's Democratic Republic of)": 'DZ',
    'Andorra (Principality of)': 'AD',
    'Angola (Republic of)': 'AO',
    'Antigua and Barbuda': 'AG',
    'Argentine Republic': 'AR',
    'Armenia (Republic of)': 'AM',
    'Australia': 'AU',
    'Austria': 'AT',
    'Azerbaijan (Republic of)': 'AZ',
    'Bahamas (Commonwealth of the)': 'BS',
    'Bahrain (Kingdom of)': 'BH',
    "Bangladesh (People's Republic of)": 'BD',
    'Barbados': 'BB',
    'Belarus (Republic of)': 'BY',
    'Belgium': 'BE',
    'Belize': 'BZ',
    'Benin (Republic of)': 'BJ',
    'Bhutan (Kingdom of)': 'BT',
    'Bolivia (Plurinational State of)': 'BO',
    'Bosnia and Herzegovina': 'BA',
    'Botswana (Republic of)': 'BW',
    'Brazil (Federative Republic of)': 'BR',
    'Brunei Darussalam': 'BN',
    'Bulgaria (Republic of)': 'BG',
    'Burkina Faso': 'BF',
    'Burundi (Republic of)': 'BI',
    'Cabo Verde (Republic of)': 'CV',
    'Cambodia (Kingdom of)': 'KH',
    'Cameroon (Republic of)': 'CM',
    'Canada': 'CA',
    'Central African Republic': 'CF',
    'Chad (Republic of)': 'TD',
    'Chile': 'CL',
    "China (People's Republic of)": 'CN',
    "China (People's Republic of) - Hong Kong": 'HK',
    "China (People's Republic of) - Macao": 'MO',
    'Colombia (Republic of)': 'CO',
    'Comoros (Union of the)': 'KM',
    'Congo (Republic of the)': 'CG',
    'Costa Rica': 'CR',
    'Croatia (Republic of)': 'HR',
    'Cuba': 'CU',
    'Cyprus (Republic of)': 'CY',
    'Czech Republic': 'CZ',
    "Côte d'Ivoire (Republic of)": 'CI',
    "Democratic People's Republic of Korea": 'KP',
    'Democratic Republic of the Congo': 'CD',
    'Denmark': 'DK',
    'Djibouti (Republic of)': 'DJ',
    'Dominica (Commonwealth of)': 'DM',
    'Dominican Republic': 'DO',
    'Ecuador': 'EC',
    'Egypt (Arab Republic of)': 'EG',
    'El Salvador (Republic of)': 'SV',
    'Equatorial Guinea (Republic of)': 'GQ',
    'Eritrea': 'ER',
    'Estonia (Republic of)': 'EE',
    'Eswatini (Kingdom of)': 'SZ',
    'Ethiopia (Federal Democratic Republic of)': 'ET',
    'Fiji (Republic of)': 'FJ',
    'Finland': 'FI',
    'France': 'FR',
    'Gabonese Republic': 'GA',
    'Gambia (Republic of the)': 'GM',
    'Georgia': 'GE',
    'Germany (Federal Republic of)': 'DE',
    'Ghana': 'GH',
    'Greece': 'GR',
    'Grenada': 'GD',
    'Guatemala (Republic of)': 'GT',
    'Guinea (Republic of)': 'GN',
    'Guinea-Bissau (Republic of)': 'GW',
    'Guyana': 'GY',
    'Haiti (Republic of)': 'HT',
    'Honduras (Republic of)': 'HN',
    'Hungary': 'HU',
    'Iceland': 'IS',
    'India (Republic of)': 'IN',
    'Indonesia (Republic of)': 'ID',
    'International Civil Aviation Organization': None,
    'Iran (Islamic Republic of)': 'IR',
    'Iraq (Republic of)': 'IQ',
    'Ireland': 'IE',
    'Israel (State of)': 'IL',
    'Italy': 'IT',
    'Jamaica': 'JM',
    'Japan': 'JP',
    'Jordan (Hashemite Kingdom of)': 'JO',
    'Kazakhstan (Republic of)': 'KZ',
    'Kenya (Republic of)': 'KE',
    'Kiribati (Republic of)': 'KI',
    'Korea (Republic of)': 'KR',
    'Kuwait (State of)': 'KW',
    'Kyrgyz Republic': 'KG',
    "Lao People's Democratic Republic": 'LA',
    'Latvia (Republic of)': 'LV',
    'Lebanon': 'LB',
    'Lesotho (Kingdom of)': 'LS',
    'Liberia (Republic of)': 'LR',
    'Libya (State of)': 'LY',
    'Lithuania (Republic of)': 'LT',
    'Luxembourg': 'LU',
    'Madagascar (Republic of)': 'MG',
    'Malawi': 'MW',
    'Malaysia': 'MY',
    'Maldives (Republic of)': 'MV',
    'Mali (Republic of)': 'ML',
    'Malta': 'MT',
    'Marshall Islands (Republic of the)': 'MH',
    'Mauritania (Islamic Republic of)': 'MR',
    'Mauritius (Republic of)': 'MU',
    'Mexico': 'MX',
    'Micronesia (Federated States of)': 'FM',
    'Moldova (Republic of)': 'MD',
    'Monaco (Principality of)': 'MC',
    'Mongolia': 'MN',
    'Montenegro': 'ME',
    'Morocco (Kingdom of)': 'MA',
    'Mozambique (Republic of)': 'MZ',
    'Myanmar (Union of)': 'MM',
    'Namibia (Republic of)': 'NA',
    'Nepal (Federal Democratic Republic of)': 'NP',
    'Netherlands (Kingdom of the)': 'NL',
    'Netherlands (Kingdom of the) - Aruba': 'AW',
    'Netherlands (Kingdom of the) - Bonaire, Sint Eustatius and Saba': 'NL',
    'Netherlands (Kingdom of the) - Curaçao': 'NL',
    'Netherlands (Kingdom of the) - Sint Maarten (Dutch part)': 'NL',
    'New Zealand': 'NZ',
    'New Zealand - Cook Islands': 'CK',
    'New Zealand - Niue': 'NU',
    'Nicaragua': 'NI',
    'Niger (Republic of the)': 'NE',
    'Nigeria (Federal Republic of)': 'NG',
    'North Macedonia (Republic of)': 'MK',
    'Norway': 'NO',
    'Oman (Sultanate of)': 'OM',
    'Pakistan (Islamic Republic of)': 'PK',
    'Palau (Republic of)': 'PW',
    'Panama (Republic of)': 'PA',
    'Papua New Guinea': 'PG',
    'Paraguay (Republic of)': 'PY',
    'Peru': 'PE',
    'Philippines (Republic of the)': 'PH',
    'Poland (Republic of)': 'PL',
    'Portugal': 'PT',
    'Qatar (State of)': 'QA',
    'Republic of Naoero': 'NR',
    'Republic of Türkiye': 'TR',
    'Romania': 'RO',
    'Russian Federation': 'RU',
    'Rwanda (Republic of)': 'RW',
    'Saint Kitts and Nevis (Federation of)': 'KN',
    'Saint Lucia': 'LC',
    'Saint Vincent and the Grenadines': 'VC',
    'Samoa (Independent State of)': 'WS',
    'San Marino (Republic of)': 'SM',
    'Sao Tome and Principe (Democratic Republic of)': 'ST',
    'Saudi Arabia (Kingdom of)': 'SA',
    'Senegal (Republic of)': 'SN',
    'Serbia (Republic of)': 'RS',
    'Seychelles (Republic of)': 'SC',
    'Sierra Leone': 'SL',
    'Singapore (Republic of)': 'SG',
    'Slovak Republic': 'SK',
    'Slovenia (Republic of)': 'SI',
    'Solomon Islands': 'SB',
    'Somalia (Federal Republic of)': 'SO',
    'South Africa (Republic of)': 'ZA',
    'South Sudan (Republic of)': 'SS',
    'Spain': 'ES',
    'Sri Lanka (Democratic Socialist Republic of)': 'LK',
    'State of Palestine (In accordance with Resolution 99 Rev. Dubai, 2018)': 'PS',
    'Sudan (Republic of the)': 'SD',
    'Suriname (Republic of)': 'SR',
    'Sweden': 'SE',
    'Switzerland (Confederation of)': 'CH',
    'Syrian Arab Republic': 'SY',
    'Tajikistan (Republic of)': 'TJ',
    'Tanzania (United Republic of)': 'TZ',
    'Thailand': 'TH',
    'Timor-Leste (Democratic Republic of)': 'TL',
    'Togolese Republic': 'TG',
    'Tonga (Kingdom of)': 'TO',
    'Trinidad and Tobago': 'TT',
    'Tunisia': 'TN',
    'Turkmenistan': 'TM',
    'Tuvalu': 'TV',
    'Uganda (Republic of)': 'UG',
    'Ukraine': 'UA',
    'United Arab Emirates': 'AE',
    'United Kingdom of Great Britain and Northern Ireland': 'GB',
    'United Nations': None,
    'United States of America': 'US',
    'Uruguay (Eastern Republic of)': 'UY',
    'Uzbekistan (Republic of)': 'UZ',
    'Vanuatu (Republic of)': 'VU',
    'Vatican City State': 'VA',
    'Venezuela (Bolivarian Republic of)': 'VE',
    'Viet Nam (Socialist Republic of)': 'VN',
    'World Meteorological Organization': None,
    'Yemen (Republic of)': 'YE',
    'Zambia (Republic of)': 'ZM',
    'Zimbabwe (Republic of)': 'ZW',
}
UNMAPPED = {
    'United Nations': 'an international organisation, not a country',
    'International Civil Aviation Organization': 'an international organisation, not a country',
    'World Meteorological Organization': 'an international organisation, not a country',
    'Vatican City State': "VA has no MCC in tools/fvflag.py's country list",
    'State of Palestine (In accordance with Resolution 99 Rev. Dubai, 2018)': "PS has no MCC in tools/fvflag.py's country list",
}
TAIWAN = ('BM', 'BN', 'BO', 'BP', 'BQ', 'BU', 'BV', 'BW', 'BX')
for _s in TAIWAN:
    UNMAPPED[_s] = 'allocated to China by Appendix 42, used by Taiwan stations: either code is wrong for some'

ALPHA = '0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ'
DROP = {'P', 'M', 'A', 'QRP'}                 # suffixes that say nothing about the country
NOWHERE = {'MM', 'AM'}                        # maritime / aeronautical mobile: no country at all
COUNTRIES = sorted({c for _, c in MCC})       # the countries the file names (the MCC list's)
MCC_LO, MCC_N = 200, 600
OFF_MCC, OFF_PFX2 = 16, 16 + 2 * 600
OFF_PFX3 = OFF_PFX2 + 2 * 36 * 36
SPLIT = '**'


def _expand(tok):
    """'XY' / 'XY-XZ' -> [(XY, 'A', 'Z'), ...]; 'XYA-XYM' -> [(XY, 'A', 'M')]"""
    if len(tok) == 7:
        a, b = tok.split('-')
        assert a[:2] == b[:2], tok
        return [(a[:2], a[2], b[2])]
    if len(tok) == 2:
        return [(tok, 'A', 'Z')]
    a, b = tok.split('-')
    assert a[0] == b[0] and len(a) == len(b) == 2, tok
    return [(a[0] + ALPHA[i], 'A', 'Z') for i in range(ALPHA.index(a[1]), ALPHA.index(b[1]) + 1)]


def series():
    """every (two-character start, third letter lo, hi, ITU name)"""
    return [(s2, lo, hi, name) for toks, name in ITU_SERIES for t in toks.split() for s2, lo, hi in _expand(t)]


def iso_of(s2, name):
    if s2 in UNMAPPED or name in UNMAPPED:
        return ''
    iso = ITU_ISO[name]
    return iso if iso in COUNTRIES else ''


def tables():
    """(grid[36][36] of ISO / SPLIT / '', [(r, c, lo, hi, iso)] for the split series)"""
    by2 = {}
    for s2, lo, hi, name in series():
        by2.setdefault(s2, []).append((lo, hi, iso_of(s2, name)))
    grid = [[''] * 36 for _ in range(36)]
    split = []
    for s2, parts in sorted(by2.items(), key=lambda kv: (ALPHA.index(kv[0][0]), ALPHA.index(kv[0][1]))):
        r, c = ALPHA.index(s2[0]), ALPHA.index(s2[1])
        whole = [p for p in parts if (p[0], p[1]) == ('A', 'Z')]
        if whole:                                  # PJ: three parts of one kingdom, all NL
            isos = {p[2] for p in whole}
            assert len(isos) == 1, (s2, parts)
            grid[r][c] = isos.pop()
        else:
            grid[r][c] = SPLIT
            for lo, hi, iso in parts:
                split.append((r, c, ALPHA.index(lo), ALPHA.index(hi), iso))
    for r in range(36):                            # a letter allocated whole: X0..X9 and a lone X too
        row = grid[r][10:]
        if row[0] and row[0] != SPLIT and all(v == row[0] for v in row):
            for c in range(10):
                if not grid[r][c]:
                    grid[r][c] = row[0]
    return grid, split


def base_call(text):
    """the part of a received call-sign field that names the country, or None"""
    t = ''
    for ch in text.upper():
        if not (ch.isascii() and (ch.isalnum() or ch == '/')):
            break
        t += ch
    parts = []
    for p in t.split('/'):
        if not p or p in DROP:
            continue
        if p in NOWHERE:
            return None
        parts.append(p)
    if not parts:
        return None
    b = parts[0]
    if len(parts) >= 2:
        a, c = parts[0], parts[1]
        b = a if (len(c) == 1 and c.isdigit()) else (c if len(c) < len(a) else a)
    return b if any(ch.isalpha() for ch in b) else None


def of_call(text):
    """the ISO code of a received call sign, '' = none (dv_country.h dvc_call is the same in C)"""
    grid, split = tables()
    b = base_call(text)
    if b is None:
        return ''
    r, c = ALPHA.index(b[0]), ALPHA.index(b[1]) if len(b) > 1 else 0
    iso = grid[r][c]
    if iso == SPLIT:
        iso = ''
        if len(b) > 2 and b[2].isalpha():
            k = ALPHA.index(b[2])
            for sr, sc, lo, hi, s in split:
                if (sr, sc) == (r, c) and lo <= k <= hi:
                    iso = s
    return iso


def of_id(rid):
    """the ISO code of a DMR / P25 radio ID, '' = none (dv_country.h dvc_id)"""
    mcc = rid // 10000 if 1000000 <= rid <= 9999999 else rid // 1000 if 100000 <= rid <= 999999 else 0
    return dict(MCC).get(mcc, '') if MCC_LO <= mcc < MCC_LO + MCC_N else ''


def build():
    grid, split = tables()
    by_mcc = {}
    for m, iso in MCC:
        assert MCC_LO <= m < MCC_LO + MCC_N and len(iso) == 2, (m, iso)
        by_mcc[m] = iso
    e = lambda s: (s.encode('ascii') + b'\0\0')[:2]
    out = b'FRCC' + bytes([1, len(split)]) + bytes(10)
    out += b''.join(e(by_mcc.get(MCC_LO + i, '')) for i in range(MCC_N))
    assert len(out) == OFF_PFX2
    out += b''.join(e(grid[r][c]) for r in range(36) for c in range(36))
    assert len(out) == OFF_PFX3
    for r, c, lo, hi, iso in split:
        out += bytes([r, c, lo, hi]) + e(iso)
    return out


def report():
    for s2, lo, hi, name in series():
        iso = iso_of(s2, name)
        why = UNMAPPED.get(s2) or UNMAPPED.get(name) or ('' if iso else 'not in the MCC country list')
        print(f'{s2}{lo}-{s2}{hi}  {iso or "--"}  {name}' + (f'  ({why})' if why else ''))


def main(argv):
    if not argv or argv[0] in ('-h', '--help'):
        print(__doc__); return 0
    if argv[0] == '--report':
        report(); return 0
    if argv[0] == '--call':
        for c in argv[1:]:
            print(f'{c}\t{of_call(c) or "-"}')
        return 0
    if argv[0] == '--id':
        for i in argv[1:]:
            print(f'{i}\t{of_id(int(i)) or "-"}')
        return 0
    data = build()
    with open(argv[0], 'wb') as f:
        f.write(data)
    print(f'{argv[0]}: {len(data)} bytes, {len(MCC)} MCCs, {len(series())} ITU series, {len(COUNTRIES)} countries')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
