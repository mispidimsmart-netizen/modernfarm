enum AppLanguage { bn, en }

class S {
  const S(this.lang);

  final AppLanguage lang;
  bool get isBn => lang == AppLanguage.bn;

  String t(String bnText, String enText) => isBn ? bnText : enText;

  String get appTitle => 'FarmEye';
  String get appSubtitle => t('স্মার্ট লাইভস্টক IoT', 'Smart Livestock IoT');

  // Navigation
  String get navDashboard => t('ড্যাশবোর্ড', 'Dashboard');
  String get navControl => t('কন্ট্রোল', 'Control');
  String get navAlerts => t('অ্যালার্ট', 'Alerts');
  String get navFarm => t('খামার', 'Farm');
  String get navSettings => t('সেটিংস', 'Settings');

  // Connection & status
  String get online => t('অনলাইন', 'Online');
  String get offline => t('অফলাইন', 'Offline');
  String get live => t('লাইভ', 'LIVE');
  String get noFarmSelected => t('কোনো ফার্ম নির্বাচিত নয়', 'No farm selected');
  String get selectFarm => t('ফার্ম বেছে নিন', 'Select Farm');
  String get selectShed => t('শেড বেছে নিন', 'Select Shed');
  String get pendingSync => t('সিংক অপেক্ষমাণ', 'Pending sync');
  String get syncNow => t('এখনই সিংক করুন', 'Sync Now');

  // Auth
  String get loginTitle => t('খামার লগইন', 'Farm Login');
  String get phoneOrEmail => t('মোবাইল নম্বর বা ইমেইল', 'Phone number or Email');
  String get phoneHint => t('যেমন: 017XXXXXXXX অথবা email@example.com', 'e.g. 017XXXXXXXX or email@example.com');
  String get password => t('পাসওয়ার্ড', 'Password');
  String get signIn => t('লগইন করুন', 'Sign In');
  String get signOut => t('সাইন আউট', 'Sign Out');
  String get invalidCredentials => t('ভুল মোবাইল নম্বর/ইমেইল বা পাসওয়ার্ড', 'Invalid phone/email or password');

  // Sensors
  String get temperature => t('তাপমাত্রা', 'Temperature');
  String get humidity => t('আর্দ্রতা', 'Humidity');
  String get ammonia => t('অ্যামোনিয়া', 'Ammonia');
  String get waterFlow => t('পানি প্রবাহ', 'Water Flow');
  String get hsiTitle => t('হিট স্ট্রেস ইনডেক্স (HSI)', 'Heat Stress Index (HSI)');
  String get chart24h => t('গত ২৪ ঘণ্টার প্রবণতা', '24-Hour Trend');

  // Automation & Control
  String get autoMode => t('অটো মোড', 'AUTO Mode');
  String get manualMode => t('ম্যানুয়াল মোড', 'MANUAL Mode');
  String get waitingHardware => t('⏳ ডিভাইস নিশ্চিত করেনি', '⏳ Waiting for hardware');
  String get hardwareConfirmed => t('বোর্ড নিশ্চিত করেছে', 'Confirmed by board');
  String get switchToManualTitle => t('ম্যানুয়াল মোডে যাবেন?', 'Switch to MANUAL Mode?');
  String get switchToManualDesc => t(
        'ম্যানুয়াল মোডে ESP32 নিজে থেকে ফ্যান, হিটার বা ফগার চালাবে না — শুধু বিপদ হলে সাইরেন বাজাবে। সমস্ত রিলে আপনি সরাসরি নিয়ন্ত্রণ করবেন।',
        'In MANUAL mode the ESP32 will NOT toggle cooling or heating relays automatically — it only sounds the alarm siren in emergencies.',
      );
  String get switchToAutoDesc => t(
        'অটো মোডে ফিরলে সক্রিয় টেম্পোরারি ওভাররাইড মুছে যাবে এবং ফার্মের স্বয়ংক্রিয় সেফটি ইঞ্জিন দায়িত্ব নেবে।',
        'Switching back to AUTO clears temporary overrides and restores automatic safety engine protection.',
      );
  String get workerReadOnly => t(
        'ওয়ার্কার অ্যাকাউন্ট: কন্ট্রোল ও হার্ডওয়্যার সীমা পরিবর্তন সীমিত',
        'Worker role: direct hardware & threshold edits are restricted',
      );
  String get safetyEngine => t('সেফটি ইঞ্জিন', 'Safety Engine');
  String get active => t('চালু', 'ON');
  String get inactive => t('বন্ধ', 'OFF');

  // Relays
  String relayLabel(String key) {
    switch (key) {
      case 'fan':
        return t('এক্সহস্ট ফ্যান', 'Exhaust Fan');
      case 'ceiling_fan':
        return t('সিলিং ফ্যান', 'Ceiling Fan');
      case 'light':
        return t('লাইট', 'Light');
      case 'heater':
        return t('হিটার', 'Heater');
      case 'fogger':
        return t('ফগার', 'Fogger');
      case 'alarm':
        return t('অ্যালার্ম / সাইরেন', 'Alarm / Siren');
      case 'sprinkler':
        return t('স্প্রিংকলার', 'Sprinkler');
      case 'circulation_fan':
        return t('সার্কুলেশন ফ্যান', 'Circulation Fan');
      default:
        return key;
    }
  }

  // Alerts & Ops
  String get acknowledge => t('দেখা হয়েছে', 'Acknowledge');
  String get resolve => t('সমাধান', 'Resolve');
  String get eggs => t('ডিম', 'Eggs');
  String get mortality => t('মৃত্যুহার', 'Mortality');
  String get feed => t('ফিড', 'Feed');
  String get finance => t('হিসাব', 'Finance');
  String get workerKiosk => t('ওয়ার্কার কিয়স্ক মোড', 'Worker Kiosk Mode');
  String get saveSettings => t('সেটিংস সংরক্ষণ করুন', 'Save Settings');
  String get cancel => t('বাতিল', 'Cancel');
  String get confirm => t('নিশ্চিত করুন', 'Confirm');
}
