const languages = ['en', 'ru', 'de'];
function chooseLanguage(saved, preferred = []) {
  if (languages.includes(saved)) return saved;
  const primary = String(preferred[0] || '').split(/[-_]/)[0].toLowerCase();
  return languages.includes(primary) ? primary : 'en';
}
module.exports = { chooseLanguage };
