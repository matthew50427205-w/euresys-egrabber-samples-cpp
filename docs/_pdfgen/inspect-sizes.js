// 진단용: 병합된 PDF 의 페이지별 사이즈 출력
const fs = require('fs');
const path = require('path');
const { PDFDocument } = require('pdf-lib');

(async () => {
  const pdf = await PDFDocument.load(fs.readFileSync(
    path.join(__dirname, '..', 'B2S_Euresys_Cpp_Samples_Guide.pdf')
  ));
  for (let i = 0; i < Math.min(3, pdf.getPageCount()); i++) {
    const p = pdf.getPage(i);
    const { width, height } = p.getSize();
    const wMm = (width * 25.4 / 72).toFixed(1);
    const hMm = (height * 25.4 / 72).toFixed(1);
    console.log(`Page ${i+1}: ${width.toFixed(2)} x ${height.toFixed(2)} pt  (${wMm} x ${hMm} mm)`);
  }
})();
