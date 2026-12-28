/// What Android sends as the title when the player gave it none (SPEC-PLAYER NA19).
///
/// From AOSP, packages/modules/Bluetooth: `Metadata.useDefaults()` and `Util.empty_data()` in `audio_util/helpers`. Always
/// the first text, except that Android 14 and 15 use the phone's language: the string `not_provided` in
/// `android/app/res/values*/strings.xml`, copied here without the test language en-XC.
const Set<String> androidNoTitle = <String>{
  'Not Provided',
  'Akunikeziwe', 'Belirtilmedi', 'Chưa cung cấp', 'Dati nav norādīti', 'Ei saatavilla', 'Ekki gefið upp',
  'Ez dira zehaztu', 'Haijawekwa', 'Hindi Ibinigay', 'Ikke angivet', 'Ikke oppgitt', 'Inte angivet',
  'Keine Angabe', 'Kiritilmagan', 'Nepateikta', 'Neposkytnuto', 'Neposkytnuté', 'Ni navedeno', 'Nie podano',
  'Nie verskaf nie', 'Niet opgegeven', 'Nije navedeno', 'Nincs megadva', 'No se proporcionó',
  'Non fornecidos', 'Non fornito', 'Non fourni', 'Not provided', 'Nu s-a specificat', 'Nuk ofrohet',
  'Não fornecidos', 'Pole esitatud', 'Sense proporcionar', 'Sin proporcionar', 'Tidak Diberikan',
  'Tidak Tersedia', 'Təmin edilməyib', 'Δεν παρέχεται', 'Берилген эмес', 'Берілмеген', 'Не вказано',
  'Не е обезбедено', 'Не е предоставено', 'Не прапанавана', 'Није наведено', 'Олгоогүй', 'Отсутствуют',
  'Մետատվյալներ չեն տրամադրվել', 'לא מוגדרים', 'ارائه نشده است', 'غير متوفر', 'فراہم نہیں کیا گیا',
  'नहीं दिया गया है', 'पुरवला नाही', 'प्रदान गरिएको छैन', 'প্রদান করা হয়নি', 'প্ৰদান কৰা হোৱা নাই',
  'ਮੁਹੱਈਆ ਨਹੀਂ ਕਰਵਾਇਆ ਗਿਆ', 'આપ્યો નથી', 'ପ୍ରଦାନ କରାଯାଇନାହିଁ', 'வழங்கப்படவில்லை', 'అందించబడలేదు', 'ಒದಗಿಸಿಲ್ಲ',
  'നൽകിയിട്ടില്ല', 'සපයා නොමැත', 'ไม่ได้ระบุ', 'ບໍ່ໄດ້ລະບຸ', 'ပေးမထားပါ', 'არ არის მითითებული', 'አልቀረበም',
  'មិនបានផ្ដល់', '未指定', '未提供', '제공되지 않음',
};
