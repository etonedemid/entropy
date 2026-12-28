// Made by tests/net uuids from bluetoothctl's own names: the UUID (short where it is one of the common ones), a space, the name.
inline constexpr std::string_view uuid_names = R"names(
0001 SDP
0003 RFCOMM
0005 TCS-BIN
0007 ATT
0008 OBEX
000f BNEP
0010 UPNP
0011 HIDP
0012 Hardcopy Control Channel
0014 Hardcopy Data Channel
0016 Hardcopy Notification
0017 AVCTP
0019 AVDTP
001b CMTP
001e MCAP Control Channel
001f MCAP Data Channel
0100 L2CAP
1000 Service Discovery Serve..
1001 Browse Group Descriptor..
1002 Public Browse Root
1101 Serial Port
1102 LAN Access Using PPP
1103 Dialup Networking
1104 IrMC Sync
1105 OBEX Object Push
1106 OBEX File Transfer
1107 IrMC Sync Command
1108 Headset
1109 Cordless Telephony
110a Audio Source
110b Audio Sink
110c A/V Remote Control Target
110d Advanced Audio Distribu..
110e A/V Remote Control
110f A/V Remote Control Cont..
1110 Intercom
1111 Fax
1112 Headset AG
1113 WAP
1114 WAP Client
1115 PANU
1116 NAP
1117 GN
1118 Direct Printing
1119 Reference Printing
111a Basic Imaging Profile
111b Imaging Responder
111c Imaging Automatic Archive
111d Imaging Referenced Obje..
111e Handsfree
111f Handsfree Audio Gateway
1120 Direct Printing Referen..
1121 Reflected UI
1122 Basic Printing
1123 Printing Status
1124 Human Interface Device...
1125 Hardcopy Cable Replacem..
1126 HCR Print
1127 HCR Scan
1128 Common ISDN Access
112d SIM Access
112e Phonebook Access Client
112f Phonebook Access Server
1130 Phonebook Access
1131 Headset HS
1132 Message Access Server
1133 Message Notification Se..
1134 Message Access Profile
1135 GNSS
1136 GNSS Server
1137 3D Display
1138 3D Glasses
1139 3D Synchronization
113a MPS Profile
113b MPS Service
1200 PnP Information
1201 Generic Networking
1202 Generic File Transfer
1203 Generic Audio
1204 Generic Telephony
1205 UPNP Service
1206 UPNP IP Service
1300 UPNP IP PAN
1301 UPNP IP LAP
1302 UPNP IP L2CAP
1303 Video Source
1304 Video Sink
1305 Video Distribution
1400 HDP
1401 HDP Source
1402 HDP Sink
1800 Generic Access Profile
1801 Generic Attribute Profile
1802 Immediate Alert
1803 Link Loss
1804 Tx Power
1805 Current Time Service
1806 Reference Time Update S..
1807 Next DST Change Service
1808 Glucose
1809 Health Thermometer
180a Device Information
180d Heart Rate
180e Phone Alert Status Serv..
180f Battery Service
1810 Blood Pressure
1811 Alert Notification Serv..
1812 Human Interface Device
1813 Scan Parameters
1814 Running Speed and Cadence
1815 Automation IO
1816 Cycling Speed and Cadence
1818 Cycling Power
1819 Location and Navigation
181a Environmental Sensing
181b Body Composition
181c User Data
181d Weight Scale
181e Bond Management
181f Continuous Glucose Moni..
1820 Internet Protocol Support
1821 Indoor Positioning
1822 Pulse Oximeter
1823 HTTP Proxy
1824 Transport Discovery
1825 Object Transfer
1826 Fitness Machine
1827 Mesh Provisioning
1828 Mesh Proxy
1843 Audio Input Control
1844 Volume Control
1845 Volume Offset Control
1846 Coordinated Set Identif..
1848 Media Control
1849 Generic Media Control
184b Telephony Bearer
184c Generic Telephony Bearer
184d Microphone Control
184e Audio Stream Control
184f Broadcast Audio Scan
1850 Published Audio Capabil..
1851 Basic Audio Announcement
1852 Broadcast Audio Announc..
1853 Common Audio
1854 Hearing Aid
1855 Telephony and Media Audio
1856 Public Broadcast Announ..
1858 Gaming Audio
185b Ranging Service
2a00 Device Name
2a01 Appearance
2a02 Peripheral Privacy Flag
2a03 Reconnection Address
2a04 Peripheral Preferred Co..
2a05 Service Changed
2a06 Alert Level
2a07 Tx Power Level
2a08 Date Time
2a09 Day of Week
2a0a Day Date Time
2a0c Exact Time 256
2a0d DST Offset
2a0e Time Zone
2a0f Local Time Information
2a11 Time with DST
2a12 Time Accuracy
2a13 Time Source
2a14 Reference Time Informat..
2a16 Time Update Control Point
2a17 Time Update State
2a18 Glucose Measurement
2a19 Battery Level
2a1c Temperature Measurement
2a1d Temperature Type
2a1e Intermediate Temperature
2a21 Measurement Interval
2a22 Boot Keyboard Input Rep..
2a23 System ID
2a24 Model Number String
2a25 Serial Number String
2a26 Firmware Revision String
2a27 Hardware Revision String
2a28 Software Revision String
2a29 Manufacturer Name String
2a2a IEEE 11073-20601 Regula..
2a2b Current Time
2a2c Magnetic Declination
2a31 Scan Refresh
2a32 Boot Keyboard Output Re..
2a33 Boot Mouse Input Report
2a34 Glucose Measurement Con..
2a35 Blood Pressure Measurem..
2a36 Intermediate Cuff Press..
2a37 Heart Rate Measurement
2a38 Body Sensor Location
2a39 Heart Rate Control Point
2a3f Alert Status
2a40 Ringer Control Point
2a41 Ringer Setting
2a42 Alert Category ID Bit M..
2a43 Alert Category ID
2a44 Alert Notification Cont..
2a45 Unread Alert Status
2a46 New Alert
2a47 Supported New Alert Cat..
2a48 Supported Unread Alert...
2a49 Blood Pressure Feature
2a4a HID Information
2a4b Report Map
2a4c HID Control Point
2a4d Report
2a4e Protocol Mode
2a4f Scan Interval Window
2a50 PnP ID
2a51 Glucose Feature
2a52 Record Access Control P..
2a53 RSC Measurement
2a54 RSC Feature
2a55 SC Control Point
2a56 Digital
2a58 Analog
2a5a Aggregate
2a5b CSC Measurement
2a5c CSC Feature
2a5d Sensor Location
2a63 Cycling Power Measurement
2a64 Cycling Power Vector
2a65 Cycling Power Feature
2a66 Cycling Power Control P..
2a67 Location and Speed
2a68 Navigation
2a69 Position Quality
2a6a LN Feature
2a6b LN Control Point
2a6c Elevation
2a6d Pressure
2a6e Temperature
2a6f Humidity
2a70 True Wind Speed
2a71 True Wind Direction
2a72 Apparent Wind Speed
2a73 Apparent Wind Direction
2a74 Gust Factor
2a75 Pollen Concentration
2a76 UV Index
2a77 Irradiance
2a78 Rainfall
2a79 Wind Chill
2a7a Heat Index
2a7b Dew Point
2a7c Trend
2a7d Descriptor Value Changed
2a7e Aerobic Heart Rate Lowe..
2a7f Aerobic Threshold
2a80 Age
2a81 Anaerobic Heart Rate Lo..
2a82 Anaerobic Heart Rate Up..
2a83 Anaerobic Threshold
2a84 Aerobic Heart Rate Uppe..
2a85 Date of Birth
2a86 Date of Threshold Asses..
2a87 Email Address
2a88 Fat Burn Heart Rate Low..
2a89 Fat Burn Heart Rate Upp..
2a8a First Name
2a8b Five Zone Heart Rate Li..
2a8c Gender
2a8d Heart Rate Max
2a8e Height
2a8f Hip Circumference
2a90 Last Name
2a91 Maximum Recommended Hea..
2a92 Resting Heart Rate
2a93 Sport Type for Aerobic/..
2a94 Three Zone Heart Rate L..
2a95 Two Zone Heart Rate Limit
2a96 VO2 Max
2a97 Waist Circumference
2a98 Weight
2a99 Database Change Increment
2a9a User Index
2a9b Body Composition Feature
2a9c Body Composition Measur..
2a9d Weight Measurement
2a9e Weight Scale Feature
2a9f User Control Point
2aa0 Magnetic Flux Density -..
2aa1 Magnetic Flux Density -..
2aa2 Language
2aa3 Barometric Pressure Trend
2aa4 Bond Management Control..
2aa5 Bond Management Feature
2aa6 Central Address Resolut..
2aa7 CGM Measurement
2aa8 CGM Feature
2aa9 CGM Status
2aaa CGM Session Start Time
2aab CGM Session Run Time
2aac CGM Specific Ops Contro..
2aad Indoor Positioning Conf..
2aae Latitude
2aaf Longitude
2ab0 Local North Coordinate
2ab1 Local East Coordinate
2ab2 Floor Number
2ab3 Altitude
2ab4 Uncertainty
2ab5 Location Name
2ab6 URI
2ab7 HTTP Headers
2ab8 HTTP Status Code
2ab9 HTTP Entity Body
2aba HTTP Control Point
2abb HTTPS Security
2abc TDS Control Point
2abd OTS Feature
2abe Object Name
2abf Object Type
2ac0 Object Size
2ac1 Object First-Created
2ac2 Object Last-Modified
2ac3 Object ID
2ac4 Object Properties
2ac5 Object Action Control P..
2ac6 Object List Control Point
2ac7 Object List Filter
2ac8 Object Changed
2ac9 Resolvable Private Addr..
2acc Fitness Machine Feature
2acd Treadmill Data
2ace Cross Trainer Data
2acf Step Climber Data
2ad0 Stair Climber Data
2ad1 Rower Data
2ad2 Indoor Bike Data
2ad3 Training Status
2ad4 Supported Speed Range
2ad5 Supported Inclination R..
2ad6 Supported Resistance Le..
2ad7 Supported Heart Rate Ra..
2ad8 Supported Power Range
2ad9 Fitness Machine Control..
2ada Fitness Machine Status
2adb Mesh Provisioning Data In
2adc Mesh Provisioning Data...
2add Mesh Proxy Data In
2ade Mesh Proxy Data Out
2b29 Client Supported Features
2b2a Database Hash
2b3a Server Supported Features
2b51 Telephony and Media Aud..
2b77 Audio Input State
2b78 Gain Settings Attribute
2b79 Audio Input Type
2b7a Audio Input Status
2b7b Audio Input Control Point
2b7c Audio Input Description
2b7d Volume State
2b7e Volume Control Point
2b7f Volume Flags
2b80 Offset State
2b81 Audio Location
2b82 Volume Offset Control P..
2b83 Audio Output Description
2b84 Set Identity Resolving...
2b85 Coordinated Set Size
2b86 Set Member Lock
2b87 Set Member Rank
2b93 Media Player Name
2b94 Media Player Icon Objec..
2b95 Media Player Icon URL
2b96 Track Changed
2b97 Track Title
2b98 Track Duration
2b99 Track Position
2b9a Playback Speed
2b9b Seeking Speed
2b9c Current Track Segments...
2b9d Current Track Object ID
2b9e Next Track Object ID
2b9f Parent Group Object ID
2ba0 Current Group Object ID
2ba1 Playing Order
2ba2 Playing Orders Supported
2ba3 Media State
2ba4 Media Control Point
2ba5 Media Control Point Opc..
2ba6 Search Results Object ID
2ba7 Search Control Point
2ba9 Media Player Icon Objec..
2baa Track Segments Object T..
2bab Track Object Type
2bac Group Object Type
2bb3 Bearer Provider Name
2bb4 Bearer UCI
2bb5 Bearer Technology
2bb6 Bearer URI Schemes Supp..
2bb7 Bearer Signal Strength
2bb8 Bearer Signal Strength...
2bb9 Bearer List Current Calls
2bba Content Control ID
2bbb Status Flags
2bbc Incoming Call Target Be..
2bbd Call State
2bbe Call Control Point
2bbf Call Control Point Opti..
2bc0 Termination Reason
2bc1 Incoming Call
2bc2 Call Friendly Name
2bc3 Mute
2bc4 Sink ASE
2bc5 Source ASE
2bc6 ASE Control Point
2bc7 Broadcast Audio Scan Co..
2bc8 Broadcast Receive State
2bc9 Sink PAC
2bca Sink Audio Locations
2bcb Source PAC
2bcc Source Audio Locations
2bcd Available Audio Contexts
2bce Supported Audio Contexts
2bda Hearing Aid Features
2bdb Hearing Aid Preset Cont..
2bdc Active Preset Index
fccc Wi-Fi Easy Connect Spec..
fd5f Oculus VR, LLC
fd60 Sercomm Corporation
fd61 Arendi AG
fd62 Fitbit, Inc.
fd63 Fitbit, Inc.
fd64 INRIA
fd65 Razer Inc.
fd66 Zebra Technologies Corp..
fd67 Montblanc Simplo GmbH
fd68 Ubique Innovation AG
fd69 Samsung Electronics Co...
fd6a Emerson
fd6b  rapitag GmbH
fd6c Samsung Electronics Co...
fd6d Sigma Elektro GmbH
fd6e Polidea sp. z o.o.
fd6f Apple, Inc.
fd70 GuangDong Oppo Mobile T..
fd71 GN Hearing A/S
fd72 Logitech International SA
fd73 BRControls Products BV
fd74 BRControls Products BV
fd75 Insulet Corporation
fd76 Insulet Corporation
fd77 Withings
fd78 Withings
fd79 Withings
fd7a Withings
fd7b WYZE LABS, INC.
fd7c Toshiba Information Sys..
fd7d Center for Advanced Res..
fd7e Samsung Electronics Co...
fd7f Husqvarna AB
fd80 Phindex Technologies, Inc
fd81 CANDY HOUSE, Inc.
fd82 Sony Corporation
fd83 iNFORM Technology GmbH
fd84 Tile, Inc.
fd85 Husqvarna AB
fd86 Abbott
fd87 Google LLC
fd88 Urbanminded LTD
fd89 Urbanminded LTD
fd8a Signify Netherlands B.V.
fd8b Jigowatts Inc.
fd8c Google LLC
fd8d quip NYC Inc.
fd8e Motorola Solutions
fd8f Matrix ComSec Pvt. Ltd.
fd90 Guangzhou SuperSound In..
fd91 Groove X, Inc.
fd92 Qualcomm Technologies I..
fd93 Bayerische Motoren Werk..
fd94 Hewlett Packard Enterpr..
fd95 Rigado
fd96 Google LLC
fd97 June Life, Inc.
fd98 Disney Worldwide Servic..
fd99 ABB Oy
fd9a Huawei Technologies Co...
fd9b Huawei Technologies Co...
fd9c Huawei Technologies Co...
fd9d Gastec Corporation
fd9e The Coca-Cola Company
fd9f VitalTech Affiliates LLC
fda0 Secugen Corporation
fda1 Groove X, Inc
fda2 Groove X, Inc
fda3 Inseego Corp.
fda4 Inseego Corp.
fda5 Neurostim OAB, Inc.
fda6 WWZN Information Techno..
fda7 WWZN Information Techno..
fda8 PSA Peugeot Citroën
fda9 Rhombus Systems, Inc.
fdaa Xiaomi Inc.
fdab Xiaomi Inc.
fdac Tentacle Sync GmbH
fdad Houwa System Design, k.k.
fdae Houwa System Design, k.k.
fdaf Wiliot LTD
fdb0 Proxy Technologies, Inc.
fdb1 Proxy Technologies, Inc.
fdb2 Portable Multimedia Ltd
fdb3 Audiodo AB
fdb4 HP Inc
fdb5 ECSG
fdb6 GWA Hygiene GmbH
fdb7 LivaNova USA Inc.
fdb8 LivaNova USA Inc.
fdb9 Comcast Cable Corporation
fdba Comcast Cable Corporation
fdbb Profoto
fdbc Emerson
fdbd Clover Network, Inc.
fdbe California Things Inc.
fdbf California Things Inc.
fdc0 Hunter Douglas
fdc1 Hunter Douglas
fdc2 Baidu Online Network Te..
fdc3 Baidu Online Network Te..
fdc4 Simavita (Aust) Pty Ltd
fdc5 Automatic Labs
fdc6 Eli Lilly and Company
fdc7 Eli Lilly and Company
fdc8 Hach – Danaher
fdc9 Busch-Jaeger Elektro GmbH
fdca Fortin Electronic Syste..
fdcb Meggitt SA
fdcc Shoof Technologies
fdcd Qingping Technology (Be..
fdce SENNHEISER electronic G..
fdcf Nalu Medical, Inc
fdd0 Huawei Technologies Co...
fdd1 Huawei Technologies Co...
fdd2 Bose Corporation
fdd3 FUBA Automotive Electro..
fdd4 LX Solutions Pty Limited
fdd5 Brompton Bicycle Ltd
fdd6 Ministry of Supply
fdd7 Emerson
fdd8 Jiangsu Teranovo Tech C..
fdd9 Jiangsu Teranovo Tech C..
fdda MHCS
fddb Samsung Electronics Co...
fddc 4iiii Innovations Inc.
fddd Arch Systems Inc
fdde Noodle Technology Inc.
fddf Harman International
fde0 John Deere
fde1 Fortin Electronic Syste..
fde2 Google Inc.
fde3 Abbott Diabetes Care
fde4 JUUL Labs, Inc.
fde5 SMK Corporation
fde6 Intelletto Technologies..
fde7 SECOM Co., LTD
fde8 Robert Bosch GmbH
fde9 Spacesaver Corporation
fdea SeeScan, Inc
fdeb Syntronix Corporation
fdec Mannkind Corporation
fded Pole Star
fdee Huawei Technologies Co...
fdef ART AND PROGRAM, INC.
fdf0 Google Inc.
fdf1 LAMPLIGHT Co.,Ltd
fdf2 AMICCOM Electronics Cor..
fdf3 Amersports
fdf4 O. E. M. Controls, Inc.
fdf5 Milwaukee Electric Tools
fdf6 AIAIAI ApS
fdf7 HP Inc.
fdf8 Onvocal
fdf9 INIA
fdfa Tandem Diabetes Care
fdfb Tandem Diabetes Care
fdfc Optrel AG
fdfd RecursiveSoft Inc.
fdfe ADHERIUM(NZ) LIMITED
fdff OSRAM GmbH
fe00 Amazon.com Services, Inc.
fe01 Duracell U.S. Operation..
fe02 Robert Bosch GmbH
fe03 Amazon.com Services, Inc.
fe04 OpenPath Security Inc
fe05 CORE Transport Technolo..
fe06 Qualcomm Technologies,...
fe07 Sonos, Inc.
fe08 Microsoft
fe09 Pillsy, Inc.
fe0a ruwido austria gmbh
fe0b ruwido austria gmbh
fe0c Procter & Gamble
fe0d Procter & Gamble
fe0e Setec Pty Ltd
fe0f Signify Netherlands B.V..
fe10 Lapis Semiconductor Co...
fe11 GMC-I Messtechnik GmbH
fe12 M-Way Solutions GmbH
fe13 Apple Inc.
fe14 Flextronics Internation..
fe15 Amazon.com Services, In..
fe16 Footmarks, Inc.
fe17 Telit Wireless Solution..
fe18 Runtime, Inc.
fe19 Google, Inc
fe1a Tyto Life LLC
fe1b Tyto Life LLC
fe1c NetMedia, Inc.
fe1d Illuminati Instrument C..
fe1e Smart Innovations Co.,...
fe1f Garmin International, I..
fe20 Emerson
fe21 Bose Corporation
fe22 Zoll Medical Corporation
fe23 Zoll Medical Corporation
fe24 August Home Inc
fe25 Apple, Inc.
fe26 Google
fe27 Google
fe28 Ayla Networks
fe29 Gibson Innovations
fe2a DaisyWorks, Inc.
fe2b ITT Industries
fe2c Google
fe2d SMART INNOVATION Co.,Ltd
fe2e ERi,Inc.
fe2f CRESCO Wireless, Inc
fe30 Volkswagen AG
fe31 Volkswagen AG
fe32 Pro-Mark, Inc.
fe33 CHIPOLO d.o.o.
fe34 SmallLoop LLC
fe35 HUAWEI Technologies Co...
fe36 HUAWEI Technologies Co...
fe37 Spaceek LTD
fe38 Spaceek LTD
fe39 TTS Tooltechnic Systems..
fe3a TTS Tooltechnic Systems..
fe3b Dobly Laboratories
fe3c alibaba
fe3d BD Medical
fe3e BD Medical
fe3f Friday Labs Limited
fe40 Inugo Systems Limited
fe41 Inugo Systems Limited
fe42 Nets A/S
fe43 Andreas Stihl AG & Co. KG
fe44 SK Telecom
fe45 Snapchat Inc
fe46 B&O Play A/S
fe47 General Motors
fe48 General Motors
fe49 SenionLab AB
fe4a OMRON HEALTHCARE Co., L..
fe4b Signify Netherlands B.V..
fe4c Volkswagen AG
fe4d Casambi Technologies Oy
fe4e NTT docomo
fe4f Molekule, Inc.
fe50 Google Inc.
fe51 SRAM
fe52 SetPoint Medical
fe53 3M
fe54 Motiv, Inc.
fe55 Google Inc.
fe56 Google Inc.
fe57 Dotted Labs
fe58 Nordic Semiconductor AS..
fe59 Nordic Semiconductor AS..
fe5a Cronologics Corporation
fe5b GT-tronics HK Ltd
fe5c million hunters GmbH
fe5d Grundfos A/S
fe5e Plastc Corporation
fe5f Eyefi, Inc.
fe60 Lierda Science & Techno..
fe61 Logitech International...
fe62 Indagem Tech LLC
fe63 Connected Yard, Inc.
fe64 Siemens AG
fe65 CHIPOLO d.o.o.
fe66 Intel Corporation
fe67 Lab Sensor Solutions
fe68 Capsule Technologies Inc.
fe69 Capsule Technologies Inc.
fe6a Kontakt Micro-Location...
fe6b TASER International, Inc.
fe6c TASER International, Inc.
fe6d The University of Tokyo
fe6e The University of Tokyo
fe6f LINE Corporation
fe70 Beijing Jingdong Centur..
fe71 Plume Design Inc
fe72 Abbott (formerly St. Ju..
fe73 Abbott (formerly St. Ju..
fe74 unwire
fe75 TangoMe
fe76 TangoMe
fe77 Hewlett-Packard Company
fe78 Hewlett-Packard Company
fe79 Zebra Technologies
fe7a Bragi GmbH
fe7b Orion Labs, Inc.
fe7c Telit Wireless Solution..
fe7d Aterica Health Inc.
fe7e Awear Solutions Ltd
fe7f Doppler Lab
fe80 Doppler Lab
fe81 Medtronic Inc.
fe82 Medtronic Inc.
fe83 Blue Bite
fe84 RF Digital Corp
fe85 RF Digital Corp
fe86 HUAWEI Technologies Co...
fe87 Qingdao Yeelink Informa..
fe88 SALTO SYSTEMS S.L.
fe89 B&O Play A/S
fe8a Apple, Inc.
fe8b Apple, Inc.
fe8c TRON Forum
fe8d Interaxon Inc.
fe8e ARM Ltd
fe8f CSR
fe90 JUMA
fe91 Shanghai Imilab Technol..
fe92 Jarden Safety & Security
fe93 OttoQ In
fe94 OttoQ In
fe95 Xiaomi Inc.
fe96 Tesla Motors Inc.
fe97 Tesla Motors Inc.
fe98 Currant Inc
fe99 Currant Inc
fe9a Estimote
fe9b Samsara Networks, Inc
fe9c GSI Laboratories, Inc.
fe9d Mobiquity Networks Inc
fe9e Dialog Semiconductor B.V.
fe9f Google
fea0 Google
fea1 Intrepid Control System..
fea2 Intrepid Control System..
fea3 ITT Industries
fea4 Paxton Access Ltd
fea5 GoPro, Inc.
fea6 GoPro, Inc.
fea7 UTC Fire and Security
fea8 Savant Systems LLC
fea9 Savant Systems LLC
feaa Google
feab Nokia
feac Nokia
fead Nokia
feae Nokia
feaf Nest Labs Inc
feb0 Nest Labs Inc
feb1 Electronics Tomorrow Li..
feb2 Microsoft Corporation
feb3 Taobao
feb4 WiSilica Inc.
feb5 WiSilica Inc.
feb6 Vencer Co., Ltd
feb7 Facebook, Inc.
feb8 Facebook, Inc.
feb9 LG Electronics
feba Tencent Holdings Limited
febb adafruit industries
febc Dexcom Inc
febd Clover Network, Inc
febe Bose Corporation
febf Nod, Inc.
fec0 KDDI Corporation
fec1 KDDI Corporation
fec2 Blue Spark Technologies..
fec3 360fly, Inc.
fec4 PLUS Location Systems
fec5 Realtek Semiconductor C..
fec6 Kocomojo, LLC
fec7 Apple, Inc.
fec8 Apple, Inc.
fec9 Apple, Inc.
feca Apple, Inc.
fecb Apple, Inc.
fecc Apple, Inc.
fecd Apple, Inc.
fece Apple, Inc.
fecf Apple, Inc.
fed0 Apple, Inc.
fed1 Apple, Inc.
fed2 Apple, Inc.
fed3 Apple, Inc.
fed4 Apple, Inc.
fed5 Plantronics Inc.
fed6 Broadcom
fed7 Broadcom
fed8 Google
fed9 Pebble Technology Corpo..
feda ISSC Technologies Corp.
fedb Perka, Inc.
fedc Jawbone
fedd Jawbone
fede Coin, Inc.
fedf Design SHIFT
fee0 Anhui Huami Information..
fee1 Anhui Huami Information..
fee2 Anki, Inc.
fee3 Anki, Inc.
fee4 Nordic Semiconductor ASA
fee5 Nordic Semiconductor ASA
fee6 Silvair, Inc.
fee7 Tencent Holdings Limited.
fee8 Quintic Corp.
fee9 Quintic Corp.
feea Swirl Networks, Inc.
feeb Swirl Networks, Inc.
feec Tile, Inc.
feed Tile, Inc.
feee Polar Electro Oy
feef Polar Electro Oy
fef0 Intel
fef1 CSR
fef2 CSR
fef3 Google
fef4 Google
fef5 Dialog Semiconductor GmbH
fef6 Wicentric, Inc.
fef7 Aplix Corporation
fef8 Aplix Corporation
fef9 PayPal, Inc.
fefa PayPal, Inc.
fefb Telit Wireless Solution..
fefc Gimbal, Inc.
fefd Gimbal, Inc.
fefe GN ReSound A/S
feff GN Netcom
ffef Wi-Fi Direct Specificat..
fff0 Public Key Open Credent..
fff1 ICCE Digital Key
fff2 Aliro
fff3 FiRa Consortium
fff4 FiRa Consortium
fff5 Car Connectivity Consor..
fff6 Matter Profile ID
fff7 Zigbee Direct
fff8 Mopria Alliance BLE
fff9 FIDO2 Secure Client-To-..
fffa ASTM Remote ID
fffb Direct Thread Commissio..
fffc Wireless Power Transfer..
fffd Universal Second Factor..
fffe Wireless Power Transfer
15c0a148-c273-11ea-b3de-0242ac130004 BlueZ Experimental LL p..
330859bc-7506-492d-9370-9a6f0614037f BlueZ Experimental Blue..
671b10b5-42c0-4696-9227-eb28d1b049d6 BlueZ Experimental Simu..
6e400001-b5a3-f393-e0a9-e50e24dcca9e Nordic UART Service
6e400002-b5a3-f393-e0a9-e50e24dcca9e Nordic UART TX
6e400003-b5a3-f393-e0a9-e50e24dcca9e Nordic UART RX
6fbaf188-05e0-496a-9885-d6ddfdb4e03e BlueZ Experimental ISO...
a3c87500-8ed3-4bdf-8a39-a01bebede295 Eddystone Configuration..
a3c87501-8ed3-4bdf-8a39-a01bebede295 Capabilities
a3c87502-8ed3-4bdf-8a39-a01bebede295 Active Slot
a3c87503-8ed3-4bdf-8a39-a01bebede295 Advertising Interval
a3c87504-8ed3-4bdf-8a39-a01bebede295 Radio Tx Power
a3c87505-8ed3-4bdf-8a39-a01bebede295 (Advanced) Advertised T..
a3c87506-8ed3-4bdf-8a39-a01bebede295 Lock State
a3c87507-8ed3-4bdf-8a39-a01bebede295 Unlock
a3c87508-8ed3-4bdf-8a39-a01bebede295 Public ECDH Key
a3c87509-8ed3-4bdf-8a39-a01bebede295 EID Identity Key
a3c8750a-8ed3-4bdf-8a39-a01bebede295 ADV Slot Data
a3c8750b-8ed3-4bdf-8a39-a01bebede295 (Advanced) Factory reset
a3c8750c-8ed3-4bdf-8a39-a01bebede295 (Advanced) Remain Conne..
a6695ace-ee7f-4fb9-881a-5fac66c629af BlueZ Offload Codecs
d4992530-b9ec-469f-ab01-6c481c47da1c BlueZ Experimental Debug
e95d0753-251d-470a-a062-fa1922dfa9a8 MicroBit Accelerometer...
e95d0d2d-251d-470a-a062-fa1922dfa9a8 MicroBit Scrolling Delay
e95d127b-251d-470a-a062-fa1922dfa9a8 MicroBit IO PIN Service
e95d1b25-251d-470a-a062-fa1922dfa9a8 MicroBit Temperature Pe..
e95d23c4-251d-470a-a062-fa1922dfa9a8 MicroBit Client Require..
e95d386c-251d-470a-a062-fa1922dfa9a8 MicroBit Magnetometer P..
e95d5404-251d-470a-a062-fa1922dfa9a8 MicroBit Client Events
e95d5899-251d-470a-a062-fa1922dfa9a8 MicroBit PIN AD Configu..
e95d6100-251d-470a-a062-fa1922dfa9a8 MicroBit Temperature Se..
e95d7b77-251d-470a-a062-fa1922dfa9a8 MicroBit LED Matrix state
e95d8d00-251d-470a-a062-fa1922dfa9a8 MicroBit PIN Data
e95d93af-251d-470a-a062-fa1922dfa9a8 MicroBit Event Service
e95d93b0-251d-470a-a062-fa1922dfa9a8 MicroBit DFU Control Se..
e95d93b1-251d-470a-a062-fa1922dfa9a8 MicroBit DFU Control
e95d93ee-251d-470a-a062-fa1922dfa9a8 MicroBit LED Text
e95d9715-251d-470a-a062-fa1922dfa9a8 MicroBit Magnetometer B..
e95d9775-251d-470a-a062-fa1922dfa9a8 MicroBit Event Data
e95d9882-251d-470a-a062-fa1922dfa9a8 MicroBit Button Service
e95db84c-251d-470a-a062-fa1922dfa9a8 MicroBit Requirements
e95dca4b-251d-470a-a062-fa1922dfa9a8 MicroBit Accelerometer...
e95dd822-251d-470a-a062-fa1922dfa9a8 MicroBit PWM Control
e95dd91d-251d-470a-a062-fa1922dfa9a8 MicroBit LED Service
e95dda90-251d-470a-a062-fa1922dfa9a8 MicroBit Button A State
e95dda91-251d-470a-a062-fa1922dfa9a8 MicroBit Button B State
e95df2d8-251d-470a-a062-fa1922dfa9a8 MicroBit Magnetometer S..
e95dfb11-251d-470a-a062-fa1922dfa9a8 MicroBit Magnetometer D..
e95dfb24-251d-470a-a062-fa1922dfa9a8 MicroBit Accelerometer...
)names";
