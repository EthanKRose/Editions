; "Open with" offers Editions for these files. The program that opens them with a double click stays as it is.
[Registry]
Root: HKA; Subkey: "Software\Classes\Editions.Document"; ValueType: string; ValueData: "Document"; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Classes\Editions.Document\shell\open"; ValueType: string; ValueName: "FriendlyAppName"; ValueData: "Editions"
Root: HKA; Subkey: "Software\Classes\Editions.Document\shell\open\command"; ValueType: string; ValueData: """{app}\bin\editions.exe"" ""%1"""
Root: HKA; Subkey: "Software\Classes\.docx\OpenWithProgids"; ValueType: string; ValueName: "Editions.Document"; ValueData: ""; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Classes\.dotx\OpenWithProgids"; ValueType: string; ValueName: "Editions.Document"; ValueData: ""; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Classes\.docm\OpenWithProgids"; ValueType: string; ValueName: "Editions.Document"; ValueData: ""; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Classes\.dotm\OpenWithProgids"; ValueType: string; ValueName: "Editions.Document"; ValueData: ""; Flags: uninsdeletevalue
