from itertools import islice

from cxx_template import Primes, nth


def test_prime_sieve():
    assert nth(1001) == 7927
    with Primes() as primes:
        assert list(islice(primes, 5)) == [2, 3, 5, 7, 11]
        assert next(primes) == 13
