# A1: the dump is a decrypted, intact Rev 1 image of OoT3D: `romtool verif` ends PASS, the
# exheader hash matches a decrypted image, and the product code is the USA one.
# expect: image: verif PASS, exheader decrypted + intact, CTR-P-AQEE
# expect-eur: image: verif PASS, exheader decrypted + intact, CTR-P-AQEP
# expect-jpn: image: verif PASS, exheader decrypted + intact, CTR-P-AQEJ
. tests/rom/lib.sh; rt_init
res=$(rt verif | sed -n 's/^RESULT: //p')
exh=$(rt_field verif 'exheader sha256')
code=$(rt verif | sed -n 's/^  product code  *//p')
echo "image: verif $res, exheader $exh, $code"
